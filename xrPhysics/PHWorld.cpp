#include "stdafx.h"

#include "PHWorld.h"
#include "tri-colliderknoopc/dTriList.h"
#include "PhysicsCommon.h"
#include "ExtendedGeom.h"
#include "draymotions.h"
#include "PHCollideValidator.h"
#include "../xrEngine/gamemtllib.h"
#include "params.h"
#ifdef DEBUG
#	include "debug_output.h"
#endif
#include "../xrserverentities/PHSynchronize.h"
#include "../xrserverentities/phnetstate.h"
#include "geometrybits.h"
#include "console_vars.h"
#include "../xrengine/device.h"
#include "../xrengine/defines.h"
#include "../xrcdb/xr_area.h"
#include "../xrcore/fs_internal.h"
#include <algorithm>

CPHWorld* ph_world = 0;

IPHWorld* __stdcall physics_world()
{
	return ph_world;
}

void __stdcall create_physics_world(bool mt, CObjectSpace* os, CObjectList* lo, CRenderDeviceBase* dv)
{
	ph_world = xr_new<CPHWorld>();
	VERIFY(os);
	VERIFY(dv);
	ph_world->Create(mt, os, lo, dv);
}

void __stdcall destroy_physics_world()
{
	ph_world->Destroy();
	xr_delete(ph_world);
}

CObjectSpace* __stdcall create_object_space()
{
	CFileReader* fr = xr_new<CFileReader>("ActorEditorLevel.cform");
	CObjectSpace* os = xr_new<CObjectSpace>();
	g_SpatialSpace = xr_new<ISpatial_DB>();
	g_SpatialSpacePhysic = xr_new<ISpatial_DB>();
	os->Load(fr, 0);
	return os;
}

CObjectSpace* __stdcall mesh_create_object_space(Fvector* verts, CDB::TRI* tris, const hdrCFORM& H,
                                                 CDB::build_callback build_callback)
{
	CObjectSpace* os = xr_new<CObjectSpace>();
	g_SpatialSpace = xr_new<ISpatial_DB>();
	g_SpatialSpacePhysic = xr_new<ISpatial_DB>();
	os->Create(verts, tris, H, build_callback);
	return os;
}

void __stdcall set_mtl_lib(CGameMtlLibrary* l)
{
	PGMLib = l;
}

void __stdcall destroy_object_space(CObjectSpace* & os)
{
	xr_delete(os);
}

void CPHMesh::Create(dSpaceID space, dWorldID world)
{
	Geom = dCreateTriList(space, 0, 0);
	CPHGeometryBits::init_geom(*this);
}

void CPHMesh::Destroy()
{
	dGeomDestroy(Geom);
	dTriListClass = -1;
}

#ifdef DEBUG
void CPHWorld::OnRender()
{
	debug_output().PH_DBG_Render();
}
#endif

static struct sempty_update_callback :
	public IPHWorldUpdateCallbck
{
	void update_step() {}
	void phys_shell_relcase(CPhysicsShell* sh) {}
} empty_update_callback;

CPHWorld::CPHWorld():
	m_update_callback(&empty_update_callback),
	m_default_contact_shotmark(0),
	m_default_character_contact_shotmark(0),
	m_object_space(0),
	m_level_objects(0),
	m_device(0)
{
	disable_count = 0;
	m_frame_time = 0.f;
	m_previous_frame_time = 0.f;
	b_frame_mark = false;
	m_steps_num = 0;
	m_steps_short_num = 0;
	m_frame_sum = 0.f;
	m_delay = 0;
	m_previous_delay = 0;
	m_reduce_delay = 0;
	m_update_delay_count = 0;
	b_world_freezed = false;
	b_processing = false;
	m_gravity = default_world_gravity;
	b_exist = false;
}

void CPHWorld::SetStep(float s)
{
	fixed_step = s;
	world_cfm = CFM(SPRING_S(base_cfm,base_erp,base_fixed_step), DAMPING(base_cfm,base_erp));
	world_erp = ERP(SPRING_S(base_cfm,base_erp,base_fixed_step), DAMPING(base_cfm,base_erp));
	world_spring = 1.0f * SPRING(world_cfm, world_erp);
	world_damping = 1.0f * DAMPING(world_cfm, world_erp);
	if (ph_world && ph_world->Exist())
	{
		float frame_time = Device().fTimeDelta;
		u32 it_number = iFloor(frame_time / fixed_step);
		frame_time -= it_number * fixed_step;
		ph_world->m_previous_frame_time = frame_time;
		ph_world->m_frame_time = frame_time;
	}
}

void CPHWorld::Create(bool mt, CObjectSpace* os, CObjectList* lo, CRenderDeviceBase* dv)
{
	LoadParams();
	dWorldID phWorld = 0;
	m_object_space = os;
	m_level_objects = lo;
	m_device = dv;

	Device().AddSeqFrame(this, mt);

#ifdef ODE_SLOW_SOLVER
#else
	dWorldSetAutoEnableDepthSF1(phWorld, 100000000);
#endif
	ContactGroup = dJointGroupCreate(0);
	dWorldSetGravity(phWorld, 0, -Gravity(), 0);
	Mesh.Create(0, phWorld);

	dWorldSetERP(phWorld, ERP(world_spring, world_damping));
	dWorldSetCFM(phWorld, CFM(world_spring, world_damping));

	disable_count = 0;
	m_motion_ray = dCreateRayMotions(0);
	phBoundaries.set(inl_ph_world().ObjectSpace().GetBoundingVolume());
	phBoundaries.y1 -= 30.f;
	CPHCollideValidator::Init();
	b_exist = true;

	StepNumIterations(phIterations);
	SetStep(ph_console::ph_step_time);
}

void CPHWorld::Destroy()
{
	r_spatial.clear();
	Mesh.Destroy();
#ifdef DEBUG
	debug_output().PH_DBG_Clear();
#endif
	dGeomDestroy(m_motion_ray);
	dJointGroupEmpty(ContactGroup);
	dJointGroupDestroy(ContactGroup);
	ContactFeedBacks.clear();
	ContactEffectors.clear();
	dCloseODE();
	dCylinderClassUser = -1;
	dRayMotionsClassUser = -1;

	Device().RemoveSeqFrame(this);
	b_exist = false;
}

void CPHWorld::SetGravity(float g)
{
	m_gravity = g;
	dWorldID phWorld = 0;
	dWorldSetGravity(phWorld, 0, -m_gravity, 0);
}

void CPHWorld::OnFrame()
{
	PROF_EVENT("CPHWorld::OnFrame");
	Device().StatPhysics()->Physics.Begin();
	FrameStep(Device().fTimeDelta);
	Device().StatPhysics()->Physics.End();
}

void CPHWorld::Step()
{
	PROF_EVENT("CPHWorld::Step");
#ifdef DEBUG
	debug_output().dbg_reused_queries_per_step() = 0;
	debug_output().dbg_new_queries_per_step()    = 0;
#endif

	VERIFY(b_processing||IsFreezed());

	PH_OBJECT_I i_object;
	PH_UPDATE_OBJECT_I i_update_object;

	// АВТОМАТИЧЕСКОЕ УСКОРЕННОЕ ЗАСЫПАНИЕ
	if (disable_count == 0)
	{
		// [PH-FIX-SLEEP] period of disable_count MUST stay equal to L2frames (see CBaseDisableData::Disabling)
		disable_count = worldDisablingParams.objects_params.L2frames;
		for (i_object = m_recently_disabled_objects.begin(); m_recently_disabled_objects.end() != i_object;)
		{
			CPHObject* obj = (*i_object);
			obj->check_recently_deactivated();
			++i_object;
		}
	}
	if (!IsFreezed())
		--disable_count;

	++m_steps_num;
	++m_steps_short_num;
	Device().StatPhysics()->ph_collision.Begin();

	for (i_object = m_objects.begin(); m_objects.end() != i_object;)
	{
		CPHObject* obj = (*i_object);
#ifdef DEBUG
		debug_output().DBG_ObjBeforeCollision( obj );
#endif
		obj->Collide();
#ifdef DEBUG
		debug_output().DBG_ObjAfterCollision( obj );
#endif
		++i_object;
	}

	Device().StatPhysics()->ph_collision.End();

#ifdef DEBUG
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		if( debug_output().ph_dbg_draw_mask().test(phDbgDrawEnabledAABBS) )
			debug_output().DBG_DrawPHObject(obj);
		++i_object;
	}
#endif

	for (i_object = m_objects.begin(); m_objects.end() != i_object;)
	{
		CPHObject* obj = (*i_object);
		++i_object;

#ifdef DEBUG
		debug_output().DBG_ObjBeforePhTune( obj );
#endif
		obj->PhTune(fixed_step);
#ifdef DEBUG
		debug_output().DBG_ObjeAfterPhTune( obj );
#endif
	}

	for (i_update_object = m_update_objects.begin(); m_update_objects.end() != i_update_object;)
	{
		CPHUpdateObject* obj = (*i_update_object);
		++i_update_object;
		obj->PhTune(fixed_step);
	}

	Device().StatPhysics()->ph_core.Begin();

	const u32 active_objects = m_objects.count();
	int dynamic_iterations = phIterations;
	if (active_objects > 200)
		dynamic_iterations = std::max(6, phIterations / 3);
	else if (active_objects > 80)
		dynamic_iterations = std::max(8, phIterations / 2);
	else if (active_objects > 40)
		dynamic_iterations = std::max(10, (phIterations * 3) / 4);

	dWorldSetQuickStepNumIterations(NULL, dynamic_iterations);

#ifdef DEBUG
	debug_output().dbg_bodies_num()=0;
	debug_output().dbg_joints_num()=0;
	debug_output().dbg_islands_num()=0;
#endif

	VERIFY(m_update_callback);
	m_update_callback->update_step();

	for (i_object = m_objects.begin(); m_objects.end() != i_object;)
	{
		CPHObject* obj = (*i_object);
		++i_object;
#ifdef DEBUG
		if(debug_output().ph_dbg_draw_mask().test(phDbgDrawObjectStatistics))
		{
			if(obj->Island().IsActive())
			{
				debug_output().dbg_islands_num()++;
				debug_output().dbg_joints_num()+=obj->Island().nj;
				debug_output().dbg_bodies_num()+=obj->Island().nb;
			}
		}
#endif

#ifdef DEBUG
		debug_output().DBG_ObjBeforeStep( obj );
#endif
		obj->IslandStep(fixed_step);
#ifdef DEBUG
		debug_output().DBG_ObjAfterStep( obj );
#endif
	}

	Device().StatPhysics()->ph_core.End();

	for (i_object = m_objects.begin(); m_objects.end() != i_object;)
	{
		CPHObject* obj = (*i_object);
		++i_object;
		obj->IslandReinit();

#ifdef DEBUG
		debug_output().DBG_ObjBeforePhDataUpdate( obj );
#endif
		obj->PhDataUpdate(fixed_step);
#ifdef DEBUG
		debug_output().DBG_ObjAfterPhDataUpdate( obj );
#endif
		obj->spatial_move();
	}

	for (i_update_object = m_update_objects.begin(); m_update_objects.end() != i_update_object;)
	{
		CPHUpdateObject* obj = *i_update_object;
		++i_update_object;
		obj->PhDataUpdate(fixed_step);
	}

#ifdef DEBUG
	debug_output().dbg_contacts_num()=ContactGroup->num;
#endif
	dJointGroupEmpty(ContactGroup);
	ContactFeedBacks.empty();
	ContactEffectors.empty();
}

void CPHWorld::StepTouch()
{
	PROF_EVENT("CPHWorld::StepTouch");
	PH_OBJECT_I i_object;
	for (i_object = m_objects.begin(); m_objects.end() != i_object;)
	{
		CPHObject* obj = (*i_object);
		obj->Collide();
		++i_object;
	}

	for (i_object = m_objects.begin(); m_objects.end() != i_object;)
	{
		CPHObject* obj = (*i_object);
		++i_object;
		obj->Island().Enable();
	}
	for (i_object = m_objects.begin(); m_objects.end() != i_object;)
	{
		CPHObject* obj = (*i_object);
		++i_object;
		obj->IslandReinit();
		obj->spatial_move();
	}
	dJointGroupEmpty(ContactGroup);
	ContactFeedBacks.empty();
	ContactEffectors.empty();
}

u32 CPHWorld::CalcNumSteps(u32 dTime)
{
	if (dTime < m_frame_time * 1000) return 0;
	u32 res = iCeil((float(dTime) - m_frame_time * 1000) / (fixed_step * 1000));
	return res;
};

void CPHWorld::FrameStep(dReal step)
{
	if (IsFreezed()) return;

	VERIFY(_valid(step));
	step *= phTimefactor;

	const u32 count = m_objects.count();

	// [PH-FIX-STEP-HYST] hysteresis: do not flip fixed_step every frame around the thresholds
	static u32 s_load_level = 0; // 0 - normal, 1 - medium, 2 - heavy
	switch (s_load_level)
	{
	case 0:
		if (count > 150) s_load_level = 1;
		break;
	case 1:
		if (count > 400) s_load_level = 2;
		else if (count < 120) s_load_level = 0;
		break;
	default:
		if (count < 340) s_load_level = (count > 150) ? 1 : 0;
		break;
	}

	const float target_step = (s_load_level == 2) ? 0.040f : (s_load_level == 1) ? 0.033f : ph_console::ph_step_time;

	if (target_step != fixed_step)
		SetStep(target_step);

	u32 it_number;
	float frame_time = m_frame_time;
	frame_time += step;

#ifdef DEBUG
	if(debug_output().ph_dbg_draw_mask().test(phDbgDrawObjectStatistics))
	{
		static float dbg_iterations=0.f;
		dbg_iterations=dbg_iterations*0.9f+step/fixed_step*0.1f;
		b_processing=true;
		debug_output().DBG_OutText("phys steps per frame %2.1f",dbg_iterations);
		b_processing=false;
	}
#endif

	if (!(frame_time < fixed_step))
	{
		it_number = iFloor(frame_time / fixed_step);
		frame_time -= it_number * fixed_step;
		m_previous_frame_time = m_frame_time;
		m_frame_time = frame_time;
		b_frame_mark = !b_frame_mark;
	}
	else
	{
		m_frame_time = frame_time;
		return;
	}

	const u32 max_allowed_steps = (count > 300) ? 1 : 2;
	if (it_number > max_allowed_steps)
	{
		it_number = max_allowed_steps;
		m_frame_time = 0.f;
	}

#ifdef DEBUG
	debug_output().DBG_DrawFrameStart();
	debug_output().DBG_DrawStatBeforeFrameStep();
#endif

	b_processing = true;

	for (UINT i = 0; i < it_number; ++i)
		Step();

	b_processing = false;

#ifdef DEBUG
	debug_output().DBG_DrawStatAfterFrameStep();
#endif
}

void CPHWorld::AddObject(CPHObject* object)
{
	m_objects.push_back(object);
}

void CPHWorld::AddRecentlyDisabled(CPHObject* object)
{
	m_recently_disabled_objects.push_back(object);
}

void CPHWorld::RemoveFromRecentlyDisabled(PH_OBJECT_I i)
{
	m_recently_disabled_objects.erase(i);
}

void CPHWorld::AddUpdateObject(CPHUpdateObject* object)
{
	m_update_objects.push_back(object);
}

void CPHWorld::RemoveUpdateObject(PH_UPDATE_OBJECT_I i)
{
	m_update_objects.erase(i);
}

void CPHWorld::RemoveObject(PH_OBJECT_I i)
{
	m_objects.erase((i));
}

void CPHWorld::AddFreezedObject(CPHObject* obj)
{
	m_freezed_objects.push_back(obj);
}

void CPHWorld::RemoveFreezedObject(PH_OBJECT_I i)
{
	m_freezed_objects.erase(i);
}

void CPHWorld::Freeze()
{
	R_ASSERT2(!b_world_freezed, "already freezed!!!");
	m_freezed_objects.move_items(m_objects);

	PH_OBJECT_I iter = m_freezed_objects.begin(),
	            e = m_freezed_objects.end();

	for (; e != iter; ++iter)
		(*iter)->FreezeContent();

	m_freezed_update_objects.move_items(m_update_objects);

	b_world_freezed = true;
}

void CPHWorld::UnFreeze()
{
	R_ASSERT2(b_world_freezed, "is not freezed!!!");
	PH_OBJECT_I iter = m_freezed_objects.begin(),
	            e = m_freezed_objects.end();
	for (; e != iter; ++iter)
		(*iter)->UnFreezeContent();

	m_objects.move_items(m_freezed_objects);
	m_update_objects.move_items(m_freezed_update_objects);
	b_world_freezed = false;
}

bool CPHWorld::IsFreezed()
{
	return b_world_freezed;
}

void CPHWorld::CutVelocity(float l_limit, float a_limit)
{
	PH_OBJECT_I i_object;
	for (i_object = m_objects.begin(); m_objects.end() != i_object;)
	{
		CPHObject* obj = (*i_object);
		obj->CutVelocity(l_limit, a_limit);
		++i_object;
	}
}

void CPHWorld::NetRelcase(CPhysicsShell* s)
{
	VERIFY(m_update_callback);
	m_update_callback->phys_shell_relcase(s);
	PH_UPDATE_OBJECT_I i_update_object;
	for (i_update_object = m_update_objects.begin(); m_update_objects.end() != i_update_object;)
	{
		CPHUpdateObject* obj = (*i_update_object);
		++i_update_object;
		obj->NetRelcase(s);
	}
}

u16 CPHWorld::ObjectsNumber()
{
	return m_objects.count();
}

u16 CPHWorld::UpdateObjectsNumber()
{
	return m_update_objects.count();
}

void CPHWorld::GetState(V_PH_WORLD_STATE& state)
{
	state.clear();
	PH_OBJECT_I i_object;
	for (i_object = m_objects.begin(); m_objects.end() != i_object;)
	{
		CPHObject* obj = (*i_object);
		const u16 els = obj->get_elements_number();
		for (u16 i = 0; els > i; ++i)
		{
			std::pair<CPHSynchronize*, SPHNetState> s;
			s.first = obj->get_element_sync(i);
			s.first->get_State(s.second);
			state.push_back(s);
		}
		++i_object;
	}
}

void CPHWorld::StepNumIterations(int num_it)
{
	dWorldSetQuickStepNumIterations(NULL, num_it);
}