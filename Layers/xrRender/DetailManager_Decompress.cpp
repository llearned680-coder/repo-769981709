#include "stdafx.h"
#pragma hdrstop

#include "DetailManager.h"
#include "cl_intersect.h"
#include "../../xrEngine/gamemtllib.h"

// [MT-GRASS v2] Slot generation split into
//   cache_DecompressCompute : pure function of (slot, DetailSlot, level geometry) -> thread safe
//   cache_DecompressCommit  : allocates SlotItems from poolSI (NOT thread safe) -> main/calc thread only
//   cache_DecompressBatch   : runs Compute for N slots on all cores (xr_parallel_for), then Commits in order
//
// Differences against the original cache_Decompress():
//   * triangles of the slot box are filtered ONCE per slot (passable material / sector / XZ bbox)
//     instead of once per candidate blade, vertical-ray tests against the other ~95% are skipped
//   * every task owns its CDB collider (the shared 'xrc' member is not touched by workers)
//   * no global ::Random in the hot path (it is not thread safe) - local CRandom with a slot seed
//   * the SlotItem pool entry is created only for blades that survive (original leaked the pool entry
//     on every rejected candidate)
//   * RNG consumption order per candidate is identical to the original, so the blade layout is the same

extern int ps_r__detail_mt;

//--------------------------------------------------- Decompression
IC float Interpolate(float* base, u32 x, u32 y, u32 size)
{
	float f = float(size);
	float fx = float(x) / f;
	float ifx = 1.f - fx;
	float fy = float(y) / f;
	float ify = 1.f - fy;

	float c01 = base[0] * ifx + base[1] * fx;
	float c23 = base[2] * ifx + base[3] * fx;

	float c02 = base[0] * ify + base[2] * fy;
	float c13 = base[1] * ify + base[3] * fy;

	float cx = ify * c01 + fy * c23;
	float cy = ifx * c02 + fx * c13;
	return (cx + cy) / 2;
}

IC bool InterpolateAndDither(float* alpha255, u32 x, u32 y, u32 sx, u32 sy, u32 size, int dither[16][16])
{
	clamp(x, (u32)0, size - 1);
	clamp(y, (u32)0, size - 1);
	int c = iFloor(Interpolate(alpha255, x, y, size) + .5f);
	clamp(c, 0, 255);

	u32 row = (y + sy) % 16;
	u32 col = (x + sx) % 16;
	return c > dither[col][row];
}

static inline u32 hash2(u32 x, u32 y)
{
	u64 a = ((u64)x << 32) | (u64)y;
	u64 r = 9199940308585234877ull * a + 9199940308585234877ull;
	return (u32)(r >> 32);
}

namespace
{
// One pre-filtered triangle of the slot box.
struct PreparedTri
{
	Fvector v[3];
	float min_x, max_x, min_z, max_z;
	bool outdoor; // false -> original code aborts the blade (no_push) when it reaches this triangle
};
}

// Thread safe: reads level geometry / globals only, writes only into 'out'.
void CDetailManager::cache_DecompressCompute(Slot& D, DetailSlot& DS, xrXRC& collider, DecompressResult& out)
{
	out.items.clear();
	out.apply_bounds = false;
	out.bounds.invalidate();

	// Select polygons
	Fvector bC, bD;
	D.vis.box.get_CD(bC, bD);

	collider.box_options(CDB::OPT_FULL_TEST);
	collider.box_query(g_pGameLevel->ObjectSpace.GetStaticModel(), bC, bD);
	const u32 triCount = collider.r_count();
	if (0 == triCount) return;

	CDB::TRI* tris = g_pGameLevel->ObjectSpace.GetStaticTris();
	Fvector* verts = g_pGameLevel->ObjectSpace.GetStaticVerts();

	// ---- pre-filter triangles once per slot (same order as the collider returned them)
	xr_vector<PreparedTri> prepared;
	prepared.reserve(triCount);
	for (u32 tid = 0; tid < triCount; tid++)
	{
		CDB::TRI& T = tris[collider.r_begin()[tid].id];
		SGameMtl* mtl = GMLib.GetMaterialByIdx(T.material);
		if (mtl->Flags.test(SGameMtl::flPassable)) continue;

		PreparedTri P;
		P.outdoor = true;
		if (RImplementation.pOutdoorSector)
		{
			CSector* sector = (CSector*)RImplementation.getSector(T.sector);
			if (sector != RImplementation.pOutdoorSector) P.outdoor = false;
		}
		for (int k = 0; k < 3; ++k) P.v[k] = verts[T.verts[k]];
		P.min_x = _min(P.v[0].x, _min(P.v[1].x, P.v[2].x)) - 0.01f;
		P.max_x = _max(P.v[0].x, _max(P.v[1].x, P.v[2].x)) + 0.01f;
		P.min_z = _min(P.v[0].z, _min(P.v[1].z, P.v[2].z)) - 0.01f;
		P.max_z = _max(P.v[0].z, _max(P.v[1].z, P.v[2].z)) + 0.01f;
		prepared.push_back(P);
	}

	out.apply_bounds = true; // original updates the slot bounds from here on, even when nothing survives

	// Build shading table
	float alpha255[dm_obj_in_slot][4];
	for (int i = 0; i < dm_obj_in_slot; i++)
	{
		alpha255[i][0] = 255.f * float(DS.palette[i].a0) / 15.f;
		alpha255[i][1] = 255.f * float(DS.palette[i].a1) / 15.f;
		alpha255[i][2] = 255.f * float(DS.palette[i].a2) / 15.f;
		alpha255[i][3] = 255.f * float(DS.palette[i].a3) / 15.f;
	}

	// Prepare to selection
	const float density = ps_r__Detail_density;
	const float jitter = density / 1.7f;
	const u32 d_size = iCeil(dm_slot_size / density);
	svector<int, dm_obj_in_slot> selected;

	const u32 p_rnd = hash2((u32)D.sx, (u32)D.sz);
	CRandom r_selection(0x12071980 ^ p_rnd);
	CRandom r_jitter(0x12071980 ^ p_rnd);
	CRandom r_yaw(0x12071980 ^ p_rnd);
	CRandom r_scale(0x12071980 ^ p_rnd);
	CRandom r_vis(0x5BD1E995 ^ p_rnd); // replaces the global ::Random used for the wave variant

	out.items.reserve((d_size + 1) * (d_size + 1) / 2);

	Fvector dir;
	dir.set(0.f, -1.f, 0.f);

	// Decompressing itself
	for (u32 z = 0; z <= d_size; z++)
	{
		for (u32 x = 0; x <= d_size; x++)
		{
			// shift
			u32 shift_x = r_jitter.randI(16);
			u32 shift_z = r_jitter.randI(16);

			// Interpolate and dither palette
			selected.clear();
			if ((DS.id0 != DetailSlot::ID_Empty) && InterpolateAndDither(alpha255[0], x, z, shift_x, shift_z, d_size, dither))
				selected.push_back(0);
			if ((DS.id1 != DetailSlot::ID_Empty) && InterpolateAndDither(alpha255[1], x, z, shift_x, shift_z, d_size, dither))
				selected.push_back(1);
			if ((DS.id2 != DetailSlot::ID_Empty) && InterpolateAndDither(alpha255[2], x, z, shift_x, shift_z, d_size, dither))
				selected.push_back(2);
			if ((DS.id3 != DetailSlot::ID_Empty) && InterpolateAndDither(alpha255[3], x, z, shift_x, shift_z, d_size, dither))
				selected.push_back(3);

			// Select
			if (selected.empty()) continue;
			u32 index;
			if (selected.size() == 1) index = selected[0];
			else index = selected[r_selection.randI(selected.size())];

			CDetail* Dobj = objects[DS.r_id(index)];

			DecompressItem entry;
			entry.part = index;
			SlotItem& Item = entry.item;

			// Position (XZ)
			float rx = (float(x) / float(d_size)) * dm_slot_size + D.vis.box.min.x;
			float rz = (float(z) / float(d_size)) * dm_slot_size + D.vis.box.min.z;
			Fvector Item_P;
			Item_P.set(rx + r_jitter.randFs(jitter), D.vis.box.max.y, rz + r_jitter.randFs(jitter));

			// Position (Y): first non-passable triangle hit by a vertical ray
			float y = D.vis.box.min.y - 5;
			Fvector3 terrain_normal;
			terrain_normal.set(0.f, 0.f, 0.f);

			float r_u, r_v, r_range;
			bool no_push = false;
			for (PreparedTri& T : prepared)
			{
				if (!T.outdoor)
				{
					no_push = true;
					break;
				}
				if (Item_P.x < T.min_x || Item_P.x > T.max_x || Item_P.z < T.min_z || Item_P.z > T.max_z) continue;

				if (CDB::TestRayTri(Item_P, dir, T.v, r_u, r_v, r_range, TRUE))
				{
					if (r_range >= 0)
					{
						float y_test = Item_P.y - r_range;
						if (y_test > y) y = y_test;
					}
					terrain_normal.mknormal(T.v[0], T.v[1], T.v[2]);
					break;
				}
			}

			// Slope Limit
			float DotP = terrain_normal.dotproduct(dir);
			if (DotP > -(1.0f - r_scale.randF(ps_ssfx_terrain_grass_slope * 0.8f, ps_ssfx_terrain_grass_slope))) continue;

			if (no_push) continue;
			if (y < D.vis.box.min.y) continue;
			Item_P.y = y;
			Item.normal = terrain_normal; // feeds the grass shader later

			// Angles and scale
			Item.scale = r_scale.randF(Dobj->m_fMinScale * 0.5f, Dobj->m_fMaxScale * 0.9f);
			Item.scale *= ps_current_detail_height;

			// X-Form BBox
			Fmatrix mScale, mXform;
			Fbox ItemBB;

			Item.mRotY.rotateY(r_yaw.randF(0, PI_MUL_2));

			// Terrain Alignment
			if (ps_ssfx_terrain_grass_align > 0)
			{
				Fmatrix CurrMatrix = Item.mRotY;
				Item.mRotY.j.set(terrain_normal);
				Fvector::generate_orthonormal_basis(Item.mRotY.j, Item.mRotY.i, Item.mRotY.k);
				Item.mRotY.mulB_43(CurrMatrix);
			}

			Item.mRotY.translate_over(Item_P);
			mScale.scale(Item.scale, Item.scale, Item.scale);
			mXform.mul_43(Item.mRotY, mScale);
			ItemBB.xform(Dobj->bv_bb, mXform);
			out.bounds.merge(ItemBB);

#if RENDER==R_R1
			Item.c_rgb.x = DS.r_qclr(DS.c_r, 15);
			Item.c_rgb.y = DS.r_qclr(DS.c_g, 15);
			Item.c_rgb.z = DS.r_qclr(DS.c_b, 15);
#endif
			Item.c_hemi = DS.r_qclr(DS.c_hemi, 15);
			Item.c_sun = DS.r_qclr(DS.c_dir, 15);

			// Vis-sorting
			if (!UseVS())
			{
				Item.vis_ID = 0; // always still on CPU pipe
			}
			else
			{
				if (Dobj->m_Flags.is(DO_NO_WAVING)) Item.vis_ID = 0;
				else
				{
					if (r_vis.randI(0, 3) == 0) Item.vis_ID = 2; // second wave
					else Item.vis_ID = 1; // first wave
				}
			}

			// Fields that are normally filled by the visibility pass / SlotItem ctor
			Item.mRotY_calculated = Item.mRotY;
			Item.distance = 0.f;
			Item.position.set(0.f, 0.f, 0.f);
			Item.alpha = 0.f;
			Item.alpha_target = 0.f;

			out.items.push_back(entry);
		}
	}
}

// Main/calc thread only.
void CDetailManager::cache_DecompressCommit(Slot& D, DecompressResult& in)
{
	D.type = stReady;
	if (!in.apply_bounds) return;

	for (u32 i = 0; i < u32(in.items.size()); ++i)
	{
		DecompressItem& e = in.items[i];
		SlotItem* ItemP = poolSI.create();
		*ItemP = e.item;
		D.G[e.part].items.push_back(ItemP);
	}

	// Update bounds to more tight and real ones
	D.vis.clear();
	D.vis.box.set(in.bounds);
	D.vis.box.getsphere(D.vis.sphere.P, D.vis.sphere.R);
}

void CDetailManager::cache_Decompress(Slot* S)
{
	VERIFY(S);
	cache_DecompressBatch(&S, 1);
}

void CDetailManager::cache_DecompressBatch(Slot** slots, u32 count)
{
	if (!count) return;

	xr_vector<DecompressResult> results(count);
	xr_vector<DetailSlot> db(count);
	xr_vector<u8> work(count, 0);

	// Serial prologue: QueryDB() writes DS_empty for out-of-range slots, so copy the data first.
	for (u32 i = 0; i < count; ++i)
	{
		Slot& D = *slots[i];
		if (D.empty)
		{
			D.type = stReady;
			continue;
		}
		db[i] = QueryDB(D.sx, D.sz);
		work[i] = 1;
	}

	const bool parallel = ps_r__detail_mt && count > 1;
	if (parallel)
	{
		xr_parallel_for(0u, count, [&](u32 i)
		{
			if (!work[i]) return;
			xrXRC collider; // one private CDB collider per task
			cache_DecompressCompute(*slots[i], db[i], collider, results[i]);
		});
	}
	else
	{
		for (u32 i = 0; i < count; ++i)
			if (work[i]) cache_DecompressCompute(*slots[i], db[i], xrc, results[i]);
	}

	// Serial epilogue (pool allocation + bounds), same order as the caller supplied.
	for (u32 i = 0; i < count; ++i)
	{
		if (!work[i]) continue;
		cache_DecompressCommit(*slots[i], results[i]);
	}
}
