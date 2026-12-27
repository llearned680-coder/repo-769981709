#pragma once
// ============================================================================
//  LoadMiniGame.h  -  interactive mini game that replaces the tips on the
//  loading screen ("Zone Shooting Gallery").
//
//  * all game logic lives in the engine (xrEngine), it is ticked from the
//    loading screen renderer (dxApplicationRender::load_draw_internal);
//  * mouse input is taken straight from the DirectInput buffer, so it keeps
//    working while the main thread is busy loading the level;
//  * all coordinates are "virtual" 1024x768 coordinates, the renderer maps them
//    to the screen (4:3, 16:10, 16:9 are supported by the caller).
// ============================================================================

#ifndef LOAD_MINIGAME_H_INCLUDED
#define LOAD_MINIGAME_H_INCLUDED

enum ELoadGameText
{
	LGT_SCORE = 0,
	LGT_BEST,
	LGT_AMMO,
	LGT_RELOADING,
	LGT_GAMEOVER,
	LGT_RESTART,
	LGT_HINT,
	LGT_COMBO,
	LGT_ACCURACY,
	LGT_COUNT
};

// one textured quad, virtual coordinates. fu/fv are fractions (0..1) of the
// atlas rectangle of sprite 'id' (already clipped to the play field)
struct SLoadGameSprite
{
	float x, y, w, h;
	int id;
	u32 color; // ARGB
	float fu0, fv0, fu1, fv1;
};

struct SLoadGameText
{
	float x, y;
	u32 color; // ARGB
	int align; // 0 - left, 1 - right, 2 - center (CGameFont::EAligment)
	char text[96];
};

class ENGINE_API CLoadMiniGame
{
public:
	CLoadMiniGame();

	// ---- configuration (called from CGamePersistent::LoadTitle) ----
	void SetEnabled(bool value) { m_enabled = value; }
	void SetDifficulty(int value);
	void SetText(int id, LPCSTR text);

	bool IsEnabled() const { return m_enabled; }
	bool IsRunning() const { return m_enabled && m_session; }

	// ---- session (called by the loading screen renderer) ----
	void BeginSession();
	void EndSession();

	// ---- input (called by CInput) ----
	void FeedAxis(long dx, long dy);
	void FeedButton(int physical_button, bool down);

	// ---- frame ----
	// sx, sy - screen pixels per one virtual unit
	void Update(float sx, float sy);

	const xr_vector<SLoadGameSprite>& Sprites() const { return m_sprites; }
	const xr_vector<SLoadGameText>& Texts() const { return m_texts; }

private:
	struct SInputEvent
	{
		int type; // 0 - axis, 1 - button
		long a;
		long b;
	};

	struct SEnemy
	{
		int type;
		float x, y; // y - feet position (centre for crows)
		float baseY;
		float vx;
		float scale;
		float t;
		float hit;
		float life;
		float hop;
		int hp;
		int dir; // +1 right, -1 left
		int frame;
	};

	struct SParticle
	{
		float x, y, vx, vy;
		float life, maxLife;
		float size;
		float gravity;
		u32 rgb;
	};

	struct SFloater
	{
		float x, y;
		float life;
		u32 rgb;
		char text[16];
	};

	// settings
	bool m_enabled;
	bool m_session;
	int m_difficulty;
	char m_strings[LGT_COUNT][64];

	// frame data
	xr_vector<SLoadGameSprite> m_sprites;
	xr_vector<SLoadGameText> m_texts;
	xr_vector<SInputEvent> m_events;

	// game state
	xr_vector<SEnemy> m_enemies;
	xr_vector<SParticle> m_particles;
	xr_vector<SFloater> m_floaters;
	float m_cx, m_cy; // cursor (virtual)
	int m_score, m_best;
	bool m_bestDirty;
	int m_lives, m_ammo, m_combo, m_kills, m_shots, m_hits;
	float m_reload, m_flash, m_hurt, m_spawnTimer, m_time, m_clock, m_overTime;
	bool m_over;
	bool m_newBest;
	u32 m_seed;
	unsigned long long m_lastTick;

	// helpers
	u32 Rand();
	float RandF(float a, float b);
	void NewGame();
	void LoadBest();
	void SaveBest();
	void ProcessEvents(float sx, float sy);
	void Fire();
	void StartReload();
	void HitEnemy(int index);
	void Spawn();
	void Simulate(float dt);
	void Burst(float x, float y, u32 rgb, int count, float speed, float gravity);
	void Float(float x, float y, u32 rgb, LPCSTR text);
	void GameOver();

	void Build();
	void Spr(int id, float x, float y, float w, float h, u32 color, bool flip = false);
	void Rect(float x, float y, float w, float h, u32 color);
	void Txt(float x, float y, u32 color, int align, LPCSTR text);
};

extern ENGINE_API CLoadMiniGame g_LoadMiniGame;

// pumps the DirectInput mouse buffer into the mini game (used while the main
// thread is busy loading and CInput::OnFrame is not running)
extern ENGINE_API void LoadMiniGame_PumpInput();

#endif // LOAD_MINIGAME_H_INCLUDED
