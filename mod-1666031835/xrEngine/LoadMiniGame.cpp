#include "stdafx.h"
#include "LoadMiniGame.h"
#include "LoadMiniGameAtlas.h"
#include <math.h>
#include <stdio.h>

// ============================================================================
//  Zone Shooting Gallery - loading screen mini game
//  Rules:  LMB - shoot, RMB - reload (auto reload on empty magazine).
//          Shoot bandits, snorks, boars and crows, grab artifacts.
//          Every ground enemy that crosses the whole field costs one life.
// ============================================================================

ENGINE_API CLoadMiniGame g_LoadMiniGame;

namespace
{
	// play field (virtual 1024x768 coordinates)
	const float FX0 = 196.f;
	const float FY0 = 610.f;
	const float FX1 = 828.f;
	const float FY1 = 732.f;
	const float GROUND_Y = 704.f;

	const int MAG_SIZE = 8;
	const int START_LIVES = 3;
	const int MAX_LIVES = 5;
	const float RELOAD_TIME = 0.85f;
	const float CURSOR_SPEED = 1.15f;
	const size_t MAX_ENEMIES = 24;
	const size_t MAX_PARTICLES = 160;
	const size_t MAX_FLOATERS = 12;
	const size_t MAX_EVENTS = 4096;

	enum
	{
		ET_BANDIT = 0,
		ET_SNORK,
		ET_BOAR,
		ET_CROW,
		ET_ARTIFACT
	};

	inline u32 ARGB(u32 a, u32 r, u32 g, u32 b) { return (a << 24) | (r << 16) | (g << 8) | b; }
	inline float mg_clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
	inline float mg_min(float a, float b) { return a < b ? a : b; }
	inline float mg_max(float a, float b) { return a > b ? a : b; }

	inline u32 Lerp8(u32 a, u32 b, float t)
	{
		return (u32)((float)a + ((float)b - (float)a) * t);
	}

	inline u32 BlendRGB(u32 c0, u32 c1, float t, u32 alpha)
	{
		const u32 r = Lerp8((c0 >> 16) & 255, (c1 >> 16) & 255, t);
		const u32 g = Lerp8((c0 >> 8) & 255, (c1 >> 8) & 255, t);
		const u32 b = Lerp8(c0 & 255, c1 & 255, t);
		return ARGB(alpha, r, g, b);
	}

	inline u32 WithAlpha(u32 rgb, float a)
	{
		a = mg_clamp(a, 0.f, 1.f);
		return (((u32)(a * 255.f)) << 24) | (rgb & 0x00FFFFFF);
	}

	inline u32 Hash(u32 i)
	{
		u32 h = i * 2654435761u;
		h ^= h >> 15;
		h *= 2246822519u;
		h ^= h >> 13;
		return h;
	}

	const char* kDefaultTexts[LGT_COUNT] = {
		"Score", "Best", "Ammo", "RELOADING", "GAME OVER", "Click to play again", "LMB - shoot, RMB - reload", "Combo", "Accuracy"
	};
}

CLoadMiniGame::CLoadMiniGame()
	: m_enabled(false), m_session(false), m_difficulty(1),
	  m_cx(0.f), m_cy(0.f), m_score(0), m_best(0), m_bestDirty(false),
	  m_lives(START_LIVES), m_ammo(MAG_SIZE), m_combo(0), m_kills(0), m_shots(0), m_hits(0),
	  m_reload(0.f), m_flash(0.f), m_hurt(0.f), m_spawnTimer(1.f), m_time(0.f), m_clock(0.f), m_overTime(0.f),
	  m_over(false), m_newBest(false), m_seed(0x9E3779B9u), m_lastTick(0)
{
	for (int i = 0; i < LGT_COUNT; ++i)
	{
		strncpy(m_strings[i], kDefaultTexts[i], sizeof(m_strings[i]) - 1);
		m_strings[i][sizeof(m_strings[i]) - 1] = 0;
	}
	m_sprites.reserve(512);
	m_texts.reserve(32);
	m_events.reserve(256);
	m_enemies.reserve(MAX_ENEMIES);
	m_particles.reserve(MAX_PARTICLES);
	m_floaters.reserve(MAX_FLOATERS);
}

void CLoadMiniGame::SetDifficulty(int value)
{
	if (value < 0) value = 0;
	if (value > 2) value = 2;
	m_difficulty = value;
}

void CLoadMiniGame::SetText(int id, LPCSTR text)
{
	if (id < 0 || id >= LGT_COUNT || !text || !text[0])
		return;
	strncpy(m_strings[id], text, sizeof(m_strings[id]) - 1);
	m_strings[id][sizeof(m_strings[id]) - 1] = 0;
}

// ---------------------------------------------------------------------------
//  random
// ---------------------------------------------------------------------------
u32 CLoadMiniGame::Rand()
{
	m_seed ^= m_seed << 13;
	m_seed ^= m_seed >> 17;
	m_seed ^= m_seed << 5;
	return m_seed;
}

float CLoadMiniGame::RandF(float a, float b)
{
	return a + (b - a) * ((float)(Rand() & 0xFFFF) / 65535.f);
}

// ---------------------------------------------------------------------------
//  persistence of the best score ($app_data_root$\loadgame_best.dat)
// ---------------------------------------------------------------------------
void CLoadMiniGame::LoadBest()
{
	string_path path;
	FS.update_path(path, "$app_data_root$", "loadgame_best.dat");
	FILE* f = fopen(path, "rb");
	if (!f)
		return;
	unsigned int v = 0;
	if (fread(&v, sizeof(v), 1, f) == 1 && v < 100000000u)
		m_best = (int)v;
	fclose(f);
}

void CLoadMiniGame::SaveBest()
{
	if (!m_bestDirty)
		return;
	m_bestDirty = false;
	string_path path;
	FS.update_path(path, "$app_data_root$", "loadgame_best.dat");
	FILE* f = fopen(path, "wb");
	if (!f)
		return;
	unsigned int v = (unsigned int)m_best;
	fwrite(&v, sizeof(v), 1, f);
	fclose(f);
}

// ---------------------------------------------------------------------------
//  session
// ---------------------------------------------------------------------------
void CLoadMiniGame::NewGame()
{
	m_enemies.clear();
	m_particles.clear();
	m_floaters.clear();
	m_score = 0;
	m_lives = START_LIVES;
	m_ammo = MAG_SIZE;
	m_combo = 0;
	m_kills = 0;
	m_shots = 0;
	m_hits = 0;
	m_reload = 0.f;
	m_flash = 0.f;
	m_hurt = 0.f;
	m_spawnTimer = 1.2f;
	m_time = 0.f;
	m_over = false;
	m_overTime = 0.f;
	m_newBest = false;
}

void CLoadMiniGame::BeginSession()
{
	m_session = true;
	m_lastTick = 0;
	m_clock = 0.f;
	m_events.clear();
	m_seed ^= (u32)GetTickCount();
	if (!m_seed)
		m_seed = 0x9E3779B9u;
	LoadBest();
	NewGame();
	m_cx = (FX0 + FX1) * 0.5f;
	m_cy = (FY0 + FY1) * 0.5f;
}

void CLoadMiniGame::EndSession()
{
	if (m_session)
	{
		if (m_score > m_best)
		{
			m_best = m_score;
			m_bestDirty = true;
		}
		SaveBest();
	}
	m_session = false;
	m_events.clear();
	m_sprites.clear();
	m_texts.clear();
}

// ---------------------------------------------------------------------------
//  input
// ---------------------------------------------------------------------------
void CLoadMiniGame::FeedAxis(long dx, long dy)
{
	if (!IsRunning() || m_events.size() >= MAX_EVENTS)
		return;
	SInputEvent e;
	e.type = 0;
	e.a = dx;
	e.b = dy;
	m_events.push_back(e);
}

void CLoadMiniGame::FeedButton(int physical_button, bool down)
{
	if (!IsRunning() || m_events.size() >= MAX_EVENTS)
		return;
	int logical = physical_button;
	if (GetSystemMetrics(SM_SWAPBUTTON) && physical_button <= 1)
		logical = physical_button == 0 ? 1 : 0;
	SInputEvent e;
	e.type = 1;
	e.a = logical;
	e.b = down ? 1 : 0;
	m_events.push_back(e);
}

void CLoadMiniGame::ProcessEvents(float sx, float sy)
{
	for (size_t i = 0; i < m_events.size(); ++i)
	{
		const SInputEvent e = m_events[i];
		if (e.type == 0)
		{
			m_cx = mg_clamp(m_cx + (float)e.a * CURSOR_SPEED / sx, FX0 + 2.f, FX1 - 2.f);
			m_cy = mg_clamp(m_cy + (float)e.b * CURSOR_SPEED / sy, FY0 + 2.f, FY1 - 2.f);
		}
		else if (e.b)
		{
			if (e.a == 0)
				Fire();
			else if (e.a == 1 && !m_over)
				StartReload();
		}
	}
	m_events.clear();
}

// ---------------------------------------------------------------------------
//  gameplay
// ---------------------------------------------------------------------------
void CLoadMiniGame::StartReload()
{
	if (m_reload > 0.f || m_ammo >= MAG_SIZE)
		return;
	m_reload = RELOAD_TIME;
}

void CLoadMiniGame::Burst(float x, float y, u32 rgb, int count, float speed, float gravity)
{
	for (int i = 0; i < count; ++i)
	{
		if (m_particles.size() >= MAX_PARTICLES)
			return;
		SParticle p;
		const float a = RandF(0.f, 6.2831853f);
		const float s = RandF(speed * 0.3f, speed);
		p.x = x;
		p.y = y;
		p.vx = cosf(a) * s;
		p.vy = sinf(a) * s - speed * 0.3f;
		p.maxLife = p.life = RandF(0.25f, 0.6f);
		p.size = RandF(1.5f, 3.5f);
		p.gravity = gravity;
		p.rgb = rgb;
		m_particles.push_back(p);
	}
}

void CLoadMiniGame::Float(float x, float y, u32 rgb, LPCSTR text)
{
	if (m_floaters.size() >= MAX_FLOATERS)
		m_floaters.erase(m_floaters.begin());
	SFloater f;
	f.x = x;
	f.y = y;
	f.life = 0.9f;
	f.rgb = rgb;
	strncpy(f.text, text, sizeof(f.text) - 1);
	f.text[sizeof(f.text) - 1] = 0;
	m_floaters.push_back(f);
}

void CLoadMiniGame::GameOver()
{
	m_over = true;
	m_overTime = 0.f;
	if (m_score > m_best)
	{
		m_best = m_score;
		m_bestDirty = true;
		m_newBest = true;
	}
	SaveBest();
}

static int BaseSprite(int type)
{
	switch (type)
	{
	case ET_BANDIT: return LGS_BANDIT_A;
	case ET_SNORK: return LGS_SNORK_A;
	case ET_BOAR: return LGS_BOAR_A;
	case ET_CROW: return LGS_CROW_A;
	default: return LGS_ARTIFACT;
	}
}

void CLoadMiniGame::Fire()
{
	if (m_over)
	{
		if (m_overTime > 1.0f)
			NewGame();
		return;
	}
	if (m_reload > 0.f)
		return;
	if (m_ammo <= 0)
	{
		StartReload();
		return;
	}

	--m_ammo;
	++m_shots;
	m_flash = 0.07f;

	int best = -1;
	float bestY = -1e9f;
	for (size_t i = 0; i < m_enemies.size(); ++i)
	{
		const SEnemy& e = m_enemies[i];
		const SLoadGameAtlasRect& r = g_LoadGameAtlas[BaseSprite(e.type)];
		const float w = (float)r.w * e.scale;
		const float h = (float)r.h * e.scale;
		const float top = (e.type == ET_CROW) ? (e.y - h * 0.5f) : (e.y - e.hop - h);
		const float bottom = top + h;
		if (m_cx >= e.x - w * 0.5f - 4.f && m_cx <= e.x + w * 0.5f + 4.f &&
			m_cy >= top - 4.f && m_cy <= bottom + 4.f)
		{
			if (e.y > bestY)
			{
				bestY = e.y;
				best = (int)i;
			}
		}
	}

	if (best >= 0)
		HitEnemy(best);
	else
	{
		m_combo = 0;
		Burst(m_cx, m_cy, ARGB(0, 150, 140, 110), 5, 70.f, 160.f);
	}

	if (m_ammo <= 0)
		StartReload();
}

void CLoadMiniGame::HitEnemy(int index)
{
	SEnemy& e = m_enemies[index];
	++m_hits;
	--e.hp;
	e.hit = 0.12f;

	if (e.type == ET_ARTIFACT)
	{
		Burst(e.x, e.y, ARGB(0, 90, 230, 240), 14, 120.f, 40.f);
		e.hp = 0;
	}
	else
		Burst(m_cx, m_cy, ARGB(0, 190, 40, 30), 8, 110.f, 280.f);

	if (e.hp > 0)
		return;

	static const int kPoints[5] = {50, 100, 120, 150, 250};
	++m_combo;
	++m_kills;
	const int mult = 1 + (m_combo > 8 ? 8 : m_combo) / 2;
	const int pts = kPoints[e.type] * mult;
	m_score += pts;

	char buf[16];
	xr_sprintf(buf, "+%d", pts);
	Float(e.x, e.y - 30.f, e.type == ET_ARTIFACT ? ARGB(0, 90, 230, 240) : ARGB(0, 240, 210, 80), buf);

	if (e.type == ET_ARTIFACT && m_lives < MAX_LIVES)
		++m_lives;

	m_enemies.erase(m_enemies.begin() + index);
}

void CLoadMiniGame::Spawn()
{
	if (m_enemies.size() >= MAX_ENEMIES)
		return;

	const int wave = 1 + m_kills / 8;
	const float diff = (m_difficulty == 0) ? 0.8f : (m_difficulty == 2 ? 1.3f : 1.0f);

	const u32 roll = Rand() % 100;
	int type = ET_BANDIT;
	if (roll >= 92)
		type = ET_ARTIFACT;
	else if (roll >= 82)
		type = ET_CROW;
	else if (roll >= 64 && wave >= 3)
		type = ET_BOAR;
	else if (roll >= 40 && wave >= 2)
		type = ET_SNORK;

	SEnemy e;
	e.type = type;
	e.t = RandF(0.f, 3.f);
	e.hit = 0.f;
	e.life = 4.f;
	e.hop = 0.f;
	e.frame = 0;
	e.hp = (type == ET_BOAR) ? 2 : 1;
	e.dir = (Rand() & 1) ? 1 : -1;
	e.scale = RandF(1.5f, 2.3f);
	const float depth = (e.scale - 1.5f) / 0.8f;
	e.y = GROUND_Y + 6.f + depth * 18.f;
	e.baseY = e.y;
	e.x = (e.dir > 0) ? (FX0 - 26.f) : (FX1 + 26.f);

	const float speedBoost = 1.f + (float)(wave - 1) * 0.06f;
	switch (type)
	{
	case ET_BANDIT: e.vx = RandF(48.f, 72.f); break;
	case ET_SNORK: e.vx = RandF(95.f, 135.f); break;
	case ET_BOAR: e.vx = RandF(70.f, 95.f); break;
	case ET_CROW:
		e.vx = RandF(85.f, 125.f);
		e.scale = RandF(1.4f, 2.0f);
		e.baseY = RandF(FY0 + 36.f, FY0 + 66.f);
		e.y = e.baseY;
		break;
	default:
		e.vx = RandF(-14.f, 14.f);
		e.scale = 2.0f;
		e.x = RandF(FX0 + 60.f, FX1 - 60.f);
		e.baseY = RandF(GROUND_Y + 10.f, GROUND_Y + 22.f);
		e.y = FY0 + 4.f;
		e.life = 4.5f;
		break;
	}
	e.vx *= speedBoost * diff;
	m_enemies.push_back(e);
}

void CLoadMiniGame::Simulate(float dt)
{
	m_clock += dt;
	if (m_flash > 0.f) m_flash -= dt;
	if (m_hurt > 0.f) m_hurt -= dt;

	if (m_over)
		m_overTime += dt;
	else
	{
		m_time += dt;

		if (m_reload > 0.f)
		{
			m_reload -= dt;
			if (m_reload <= 0.f)
			{
				m_reload = 0.f;
				m_ammo = MAG_SIZE;
			}
		}

		const int wave = 1 + m_kills / 8;
		const float diff = (m_difficulty == 0) ? 0.8f : (m_difficulty == 2 ? 1.3f : 1.0f);
		m_spawnTimer -= dt;
		if (m_spawnTimer <= 0.f)
		{
			Spawn();
			float interval = (1.5f - (float)(wave - 1) * 0.07f) / diff;
			m_spawnTimer = mg_max(0.38f, interval) * RandF(0.7f, 1.2f);
		}
	}

	for (size_t i = 0; i < m_enemies.size();)
	{
		SEnemy& e = m_enemies[i];
		bool remove = false;
		e.t += dt;
		if (e.hit > 0.f) e.hit -= dt;

		switch (e.type)
		{
		case ET_BANDIT:
		case ET_BOAR:
			e.x += e.vx * dt * (float)e.dir;
			e.frame = ((int)(e.t * (e.type == ET_BANDIT ? 5.f : 8.f))) & 1;
			break;
		case ET_SNORK:
			e.x += e.vx * dt * (float)e.dir;
			e.hop = fabsf(sinf(e.t * 7.f)) * 16.f;
			e.frame = e.hop > 6.f ? 1 : 0;
			break;
		case ET_CROW:
			e.x += e.vx * dt * (float)e.dir;
			e.y = e.baseY + sinf(e.t * 3.f) * 10.f;
			e.frame = ((int)(e.t * 10.f)) & 1;
			break;
		default:
			e.x += e.vx * dt;
			if (e.y < e.baseY)
				e.y += 60.f * dt;
			else
			{
				e.y = e.baseY;
				e.life -= dt;
				if (e.life <= 0.f)
					remove = true;
			}
			break;
		}

		const bool leftField = (e.dir > 0 && e.x > FX1 + 30.f) || (e.dir < 0 && e.x < FX0 - 30.f);
		if (!remove && leftField && e.type != ET_ARTIFACT)
		{
			remove = true;
			if (e.type != ET_CROW && !m_over)
			{
				--m_lives;
				m_hurt = 0.45f;
				m_combo = 0;
				Float((e.dir > 0) ? FX1 - 30.f : FX0 + 30.f, e.y - 30.f, ARGB(0, 230, 60, 50), "-1");
				if (m_lives <= 0)
					GameOver();
			}
		}

		if (remove)
			m_enemies.erase(m_enemies.begin() + i);
		else
			++i;
	}

	for (size_t i = 0; i < m_particles.size();)
	{
		SParticle& p = m_particles[i];
		p.life -= dt;
		if (p.life <= 0.f)
		{
			m_particles.erase(m_particles.begin() + i);
			continue;
		}
		p.vy += p.gravity * dt;
		p.x += p.vx * dt;
		p.y += p.vy * dt;
		++i;
	}

	for (size_t i = 0; i < m_floaters.size();)
	{
		SFloater& f = m_floaters[i];
		f.life -= dt;
		f.y -= 28.f * dt;
		if (f.life <= 0.f)
			m_floaters.erase(m_floaters.begin() + i);
		else
			++i;
	}
}

// ---------------------------------------------------------------------------
//  frame
// ---------------------------------------------------------------------------
void CLoadMiniGame::Update(float sx, float sy)
{
	m_sprites.clear();
	m_texts.clear();
	if (!IsRunning())
		return;

	if (sx < 0.05f) sx = 1.f;
	if (sy < 0.05f) sy = 1.f;

	const unsigned long long now = GetTickCount64();
	float dt = m_lastTick ? (float)(now - m_lastTick) * 0.001f : 0.016f;
	m_lastTick = now;
	if (dt < 0.f) dt = 0.f;
	if (dt > 0.25f) dt = 0.25f; // loading frames are rare - never teleport the enemies

	ProcessEvents(sx, sy);
	Simulate(dt);
	Build();
}

void CLoadMiniGame::Spr(int id, float x, float y, float w, float h, u32 color, bool flip)
{
	if (m_sprites.size() >= 900 || w <= 0.f || h <= 0.f)
		return;
	const float cx0 = mg_max(x, FX0);
	const float cy0 = mg_max(y, FY0);
	const float cx1 = mg_min(x + w, FX1);
	const float cy1 = mg_min(y + h, FY1);
	if (cx1 <= cx0 || cy1 <= cy0)
		return;

	SLoadGameSprite s;
	s.id = id;
	s.color = color;
	s.x = cx0;
	s.y = cy0;
	s.w = cx1 - cx0;
	s.h = cy1 - cy0;
	float u0 = (cx0 - x) / w;
	float u1 = (cx1 - x) / w;
	if (flip)
	{
		const float t = u0;
		u0 = 1.f - u1;
		u1 = 1.f - t;
	}
	s.fu0 = u0;
	s.fu1 = u1;
	s.fv0 = (cy0 - y) / h;
	s.fv1 = (cy1 - y) / h;
	m_sprites.push_back(s);
}

void CLoadMiniGame::Rect(float x, float y, float w, float h, u32 color)
{
	Spr(LGS_WHITE, x, y, w, h, color);
}

void CLoadMiniGame::Txt(float x, float y, u32 color, int align, LPCSTR text)
{
	if (m_texts.size() >= 32)
		return;
	SLoadGameText t;
	t.x = x;
	t.y = y;
	t.color = color;
	t.align = align;
	strncpy(t.text, text, sizeof(t.text) - 1);
	t.text[sizeof(t.text) - 1] = 0;
	m_texts.push_back(t);
}

void CLoadMiniGame::Build()
{
	const float W = FX1 - FX0;
	const float H = FY1 - FY0;

	// ---- frame + sky --------------------------------------------------------
	Rect(FX0 - 2.f, FY0 - 2.f, W + 4.f, H + 4.f, ARGB(255, 74, 70, 56));
	const int bands = 10;
	for (int i = 0; i < bands; ++i)
	{
		const float t = (float)i / (float)(bands - 1);
		const float y0 = FY0 + (GROUND_Y - FY0) * (float)i / (float)bands;
		const float y1 = FY0 + (GROUND_Y - FY0) * (float)(i + 1) / (float)bands;
		Rect(FX0, y0, W, y1 - y0 + 0.5f, BlendRGB(0x0E1410, 0x5C5A2E, t * t, 255));
	}
	// pale radioactive moon
	Spr(LGS_GLOW, FX0 + 470.f + sinf(m_clock * 0.2f) * 4.f, FY0 + 6.f, 74.f, 74.f, ARGB(150, 200, 220, 140));

	// ---- skyline (static silhouettes) --------------------------------------
	for (int i = 0; i < 20; ++i)
	{
		const u32 h = Hash((u32)i + 7u);
		const float bw = 24.f + (float)(h & 15);
		const float bh = 14.f + (float)((h >> 4) & 31);
		const float bx = FX0 + (float)i * 33.f - 10.f;
		Rect(bx, GROUND_Y - bh, bw, bh + 1.f, ARGB(255, 22, 27, 18));
		if ((h >> 9) & 1)
		{
			const bool lit = (((int)(m_clock * 1.5f) + i) % 7) != 0;
			if (lit)
				Rect(bx + 5.f, GROUND_Y - bh + 5.f, 3.f, 3.f, ARGB(255, 184, 154, 58));
		}
	}
	for (int i = 0; i < 5; ++i)
	{
		const u32 h = Hash((u32)i * 31u + 3u);
		const float tx = FX0 + 30.f + (float)i * 140.f + (float)(h & 31);
		Spr(LGS_TREE, tx, GROUND_Y - 62.f, 48.f, 64.f, ARGB(255, 30, 36, 26));
	}

	// ---- ground -------------------------------------------------------------
	Rect(FX0, GROUND_Y, W, FY1 - GROUND_Y, ARGB(255, 32, 29, 21));
	Rect(FX0, GROUND_Y, W, 2.f, ARGB(255, 70, 64, 44));
	for (int i = 0; i < 26; ++i)
	{
		const u32 h = Hash((u32)i + 99u);
		Rect(FX0 + (float)(h % 620u), GROUND_Y + 3.f + (float)((h >> 10) % 22u), 5.f, 1.f, ARGB(255, 52, 56, 30));
	}

	// ---- enemies (back to front) ------------------------------------------
	int order[MAX_ENEMIES];
	const int n = (int)m_enemies.size();
	for (int i = 0; i < n && i < (int)MAX_ENEMIES; ++i)
	{
		int j = i;
		while (j > 0 && m_enemies[order[j - 1]].y > m_enemies[i].y)
		{
			order[j] = order[j - 1];
			--j;
		}
		order[j] = i;
	}
	for (int k = 0; k < n && k < (int)MAX_ENEMIES; ++k)
	{
		const SEnemy& e = m_enemies[order[k]];
		const int id = BaseSprite(e.type) + ((e.type == ET_ARTIFACT) ? 0 : e.frame);
		const SLoadGameAtlasRect& r = g_LoadGameAtlas[id];
		const float w = (float)r.w * e.scale;
		const float h = (float)r.h * e.scale;
		u32 col = 0xFFFFFFFF;
		if (e.hit > 0.f)
			col = ARGB(255, 255, 120, 110);

		if (e.type == ET_ARTIFACT)
		{
			const float pulse = 0.6f + 0.4f * sinf(m_clock * 6.f);
			float a = 1.f;
			if (e.life < 1.2f && e.y >= e.baseY)
				a = mg_max(0.f, e.life / 1.2f);
			Spr(LGS_GLOW, e.x - 22.f, e.y - h - 12.f, 44.f, 44.f, WithAlpha(0x5AE6F0, 0.55f * pulse * a));
			Spr(id, e.x - w * 0.5f, e.y - h, w, h, WithAlpha(0xFFFFFF, a));
		}
		else if (e.type == ET_CROW)
		{
			Spr(id, e.x - w * 0.5f, e.y - h * 0.5f, w, h, col, e.dir < 0);
		}
		else
		{
			Spr(LGS_GLOW, e.x - w * 0.5f, e.y - 4.f, w, 8.f, ARGB(110, 0, 0, 0));
			Spr(id, e.x - w * 0.5f, e.y - e.hop - h, w, h, col, e.dir < 0);
		}
	}

	// ---- particles ------------------------------------------------------------
	for (size_t i = 0; i < m_particles.size(); ++i)
	{
		const SParticle& p = m_particles[i];
		Rect(p.x - p.size * 0.5f, p.y - p.size * 0.5f, p.size, p.size, WithAlpha(p.rgb, p.life / p.maxLife));
	}

	// ---- floating texts -------------------------------------------------------
	for (size_t i = 0; i < m_floaters.size(); ++i)
	{
		const SFloater& f = m_floaters[i];
		Txt(f.x, f.y, WithAlpha(f.rgb, f.life / 0.9f), 2, f.text);
	}

	// ---- overlays -------------------------------------------------------------
	if (m_hurt > 0.f)
		Rect(FX0, FY0, W, H, WithAlpha(0xC81E1E, 0.38f * (m_hurt / 0.45f)));
	if (m_flash > 0.f)
		Rect(FX0, FY0, W, H, ARGB(26, 255, 244, 200));

	// ---- HUD ------------------------------------------------------------------
	char buf[256];
	xr_sprintf(buf, "%s: %d   %s: %d", m_strings[LGT_SCORE], m_score, m_strings[LGT_BEST], m_best > m_score ? m_best : m_score);
	Txt(FX0 + 8.f, FY0 + 2.f, ARGB(255, 214, 206, 170), 0, buf);
	if (m_combo >= 2)
	{
		xr_sprintf(buf, "%s x%d", m_strings[LGT_COMBO], 1 + (m_combo > 8 ? 8 : m_combo) / 2);
		Txt(FX0 + 8.f, FY0 + 20.f, ARGB(255, 240, 190, 60), 0, buf);
	}
	for (int i = 0; i < m_lives; ++i)
		Spr(LGS_HEART, FX1 - 20.f - (float)i * 20.f, FY0 + 6.f, 18.f, 16.f, 0xFFFFFFFF);

	for (int i = 0; i < MAG_SIZE; ++i)
	{
		const bool have = (i < m_ammo);
		Spr(LGS_BULLET, FX0 + 8.f + (float)i * 9.f, GROUND_Y + 8.f, 7.f, 16.f,
			have ? 0xFFFFFFFF : ARGB(70, 255, 255, 255));
	}

	if (m_reload > 0.f)
		Txt((FX0 + FX1) * 0.5f, GROUND_Y + 6.f, ARGB(255, 240, 200, 70), 2, m_strings[LGT_RELOADING]);
	else if (m_time < 9.f && !m_over)
		Txt((FX0 + FX1) * 0.5f, GROUND_Y + 6.f, ARGB(200, 150, 146, 120), 2, m_strings[LGT_HINT]);

	// ---- game over --------------------------------------------------------------
	if (m_over)
	{
		Rect(FX0, FY0, W, H, ARGB(170, 0, 0, 0));
		Txt((FX0 + FX1) * 0.5f, FY0 + 18.f, ARGB(255, 230, 70, 60), 2, m_strings[LGT_GAMEOVER]);
		const int acc = m_shots > 0 ? (m_hits * 100) / m_shots : 0;
		xr_sprintf(buf, "%s: %d   %s: %d   %s: %d%%", m_strings[LGT_SCORE], m_score, m_strings[LGT_BEST], m_best, m_strings[LGT_ACCURACY], acc);
		Txt((FX0 + FX1) * 0.5f, FY0 + 46.f, m_newBest ? ARGB(255, 120, 235, 120) : ARGB(255, 214, 206, 170), 2, buf);
		if (m_overTime > 1.0f)
			Txt((FX0 + FX1) * 0.5f, FY0 + 78.f, ARGB(255, 170, 166, 140), 2, m_strings[LGT_RESTART]);
	}

	// ---- crosshair --------------------------------------------------------------
	const u32 chCol = (m_reload > 0.f) ? ARGB(200, 255, 140, 90) : 0xFFFFFFFF;
	Spr(LGS_CROSSHAIR, m_cx - 14.f, m_cy - 14.f, 28.f, 28.f, chCol);
}

