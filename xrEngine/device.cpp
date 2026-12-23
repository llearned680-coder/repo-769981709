#include "stdafx.h"
#include "../xrCDB/frustum.h"
#include "xr_ioconsole.h"
#include "xr_input.h"
#include "../xrCore/profiler.h"

#pragma warning(disable:4995)
// mmsystem.h
#define MMNOSOUND
#define MMNOMIDI
#define MMNOAUX
#define MMNOMIXER
#define MMNOJOY
#include <mmsystem.h>
// d3dx9.h
#include <d3dx9.h>
#pragma warning(default:4995)

#include "x_ray.h"
#include "discord\discord.h"
#include "render.h"
#include "renderdoc_integration.h"
#include <chrono>

// must be defined before include of FS_impl.h
#define INCLUDE_FROM_ENGINE
#include "../xrCore/FS_impl.h"

#ifdef INGAME_EDITOR
# include "../include/editor/ide.hpp"
# include "engine_impl.hpp"
#endif // #ifdef INGAME_EDITOR

#include "xrSash.h"
#include "igame_persistent.h"
#include "shader_bus.h"

#include "CustomHUD.h"
#include "EngineThreading.h"
#if XRCORE_PROFILER == PROFILER_OPTICK
#include <shellapi.h>
#include <evntrace.h>
#endif
#include "IGame_Level.h"

#include "Rain.h"

#pragma comment( lib, "d3dx9.lib" )

ENGINE_API CRenderDevice Device;
ENGINE_API CLoadScreenRenderer load_screen_renderer;
ENGINE_API CRenderDevice* DevicePtr = nullptr;

ENGINE_API xr_atomic_bool g_bRendering = false;
extern ENGINE_API float psHUD_FOV;

BOOL g_bLoaded = FALSE;
extern ENGINE_API BOOL g_appLoaded;
ref_light precache_light = 0;

BOOL mt_calc_bones = TRUE;
BOOL psLua_ParallelGC = TRUE;
BOOL psLua_ParallelGC_debug = FALSE;
BOOL psLuaGCAlways = TRUE;

extern discord::Core* discord_core;
extern bool use_discord;

extern Fvector4 ps_ssfx_grass_interactive;
ENGINE_API float refresh_rate = 0; // Renderer refresh selection still publishes this value.

BOOL CRenderDevice::Begin()
{
	PROF_EVENT("Render: Begin");

#ifndef DEDICATED_SERVER
	switch (m_pRender->GetDeviceState())
	{
	case IRenderDeviceRender::dsOK:
		break;

	case IRenderDeviceRender::dsLost:
        ResetFramePacing();
		// If the device was lost, do not render until we get it back
		Sleep(33);
		return FALSE;
		break;

	case IRenderDeviceRender::dsNeedReset:
		// Check if the device is ready to be reset
		Reset();
		break;

	default:
		R_ASSERT(0);
	}

	m_pRender->Begin();

	FPU::m24r();
	g_bRendering = true;
#endif
	return TRUE;
}

void CRenderDevice::Clear()
{
	m_pRender->Clear();
}

extern void CheckPrivilegySlowdown();


void CRenderDevice::End(void)
{
	PROF_EVENT("Render: End");

#ifndef DEDICATED_SERVER


#ifdef INGAME_EDITOR
    bool load_finished = false;
#endif // #ifdef INGAME_EDITOR
	if (dwPrecacheFrame)
	{
		::Sound->set_master_volume(0.f);
		dwPrecacheFrame--;

		if (!dwPrecacheFrame)
		{
#ifdef INGAME_EDITOR
            load_finished = true;
#endif // #ifdef INGAME_EDITOR

			Timer.Start();

			m_pRender->updateGamma();

			if (precache_light)
			{
				precache_light->set_active(false);
				precache_light.destroy();
			}
			::Sound->set_master_volume(1.f);

			m_pRender->ResourcesDestroyNecessaryTextures();

			Msg("* [x-ray]: Handled Necessary Textures Destruction");
			Memory.mem_compact();
			//Msg("* MEMORY USAGE: %lld K", Memory.mem_usage() / 1024);
			//Msg("* End of synchronization A[%d] R[%d]", b_is_Active, b_is_Ready);

#ifdef FIND_CHUNK_BENCHMARK_ENABLE
            g_find_chunk_counter.flush();
#endif // FIND_CHUNK_BENCHMARK_ENABLE

			CheckPrivilegySlowdown();

			if (g_pGamePersistent->GameType() == 1) //haCk
			{
				WINDOWINFO wi;
				GetWindowInfo(m_hWnd, &wi);
				if (wi.dwWindowStatus != WS_ACTIVECAPTION)
					Pause(TRUE, TRUE, TRUE, "application start");
			}
		}
	}

	g_bRendering = false;
	// end scene
	// Present goes here, so call OA Frame end.
	if (g_SASH.IsBenchmarkRunning())
		g_SASH.DisplayFrame(Device.fTimeGlobal);
	m_pRender->End();

# ifdef INGAME_EDITOR
    if (load_finished && m_editor)
        m_editor->on_load_finished();
# endif // #ifdef INGAME_EDITOR
#endif
}

void CRenderDevice::PreCache(u32 amount, bool b_draw_loadscreen, bool b_wait_user_input)
{
#ifdef DEDICATED_SERVER
    amount = 0;
#else
	if (m_pRender->GetForceGPU_REF())
		amount = 0;
#endif

	dwPrecacheFrame = dwPrecacheTotal = amount;
	if (amount && !precache_light && g_pGameLevel && g_loading_events.empty())
	{
		precache_light = ::Render->light_create();
		precache_light->set_shadow(false);
		precache_light->set_position(vCameraPosition);
		precache_light->set_color(255, 255, 255);
		precache_light->set_range(5.0f);
		precache_light->set_active(true);
	}

	if (amount && b_draw_loadscreen && !load_screen_renderer.b_registered)
	{
		load_screen_renderer.start(b_wait_user_input);
	}
}

int g_svDedicateServerUpdateReate = 100;

ENGINE_API xr_list<LOADING_EVENT> g_loading_events;

extern bool IsMainMenuActive(); //ECO_RENDER add

static HMONITOR g_StartupMonitor = NULL;

#include "MonitorList.h"

static void InitMonitor()
{
	if (g_StartupMonitor)
		return;

	HMONITOR chosen = ResolveSelectedMonitor();
	if (chosen)
	{
		MONITORINFO mi;
		mi.cbSize = sizeof(mi);
		if (GetMonitorInfoA(chosen, &mi))
		{
			g_StartupMonitor = chosen;
			return;
		}
		Msg("! vid_monitor: resolved handle is invalid, using Auto");
	}

	POINT cursorPos;
	GetCursorPos(&cursorPos);
	g_StartupMonitor = MonitorFromPoint(cursorPos, MONITOR_DEFAULTTOPRIMARY);
}

ENGINE_API void ResetStartupMonitor()
{
	g_StartupMonitor = NULL;
}

ENGINE_API void SetStartupMonitor(HMONITOR h)
{
	g_StartupMonitor = h;
}

ENGINE_API HMONITOR GetStartupMonitor()
{
	InitMonitor();
	return g_StartupMonitor;
}

void GetMonitorResolution(u32& horizontal, u32& vertical)
{
	InitMonitor();

	MONITORINFO mi;
	mi.cbSize = sizeof(mi);
	if (GetMonitorInfoA(g_StartupMonitor, &mi))
	{
		horizontal = mi.rcMonitor.right - mi.rcMonitor.left;
		vertical = mi.rcMonitor.bottom - mi.rcMonitor.top;
	}
	else
	{
		RECT desktop;
		const HWND hDesktop = GetDesktopWindow();
		GetWindowRect(hDesktop, &desktop);
		horizontal = desktop.right - desktop.left;
		vertical = desktop.bottom - desktop.top;
	}
}

void GetMonitorPosition(int& x, int& y)
{
	InitMonitor();

	MONITORINFO mi;
	mi.cbSize = sizeof(mi);
	if (GetMonitorInfoA(g_StartupMonitor, &mi))
	{
		x = mi.rcMonitor.left;
		y = mi.rcMonitor.top;
	}
	else
	{
		x = 0;
		y = 0;
	}
}

float GetMonitorRefresh()
{
	DEVMODE lpDevMode;
	memset(&lpDevMode, 0, sizeof(DEVMODE));
	lpDevMode.dmSize = sizeof(DEVMODE);
	lpDevMode.dmDriverExtra = 0;

	if (EnumDisplaySettings(NULL, ENUM_CURRENT_SETTINGS, &lpDevMode) == 0)
	{
		return 1.f / 60.f;
	}
	else
		return 1.f / lpDevMode.dmDisplayFrequency;
}

extern int ps_framelimiter;
extern u32 g_screenmode;
static void snip_WatchdogTick(); // [snip-fix:v3:decl]
static void snip_ProcessPendingActivate(); // [snip-fix:v4:decl]

#if XRCORE_PROFILER == PROFILER_OPTICK
int psOptickCaptureFrames = 0;
static u32 optickCaptureFramesLeft = 0;
static string_path optickCapturePath = {};
static bool optickCaptureSavePending = false;
static bool optickStartupCapturing = false;
static u32 optickStartupMenuFrame = u32(-1);
static s64 optickStartupEntryTime = 0;
static double optickStartupPreEntryMs = 0;
static bool optickLoadGameEnabled = false;
static DWORD optickLoadGameMainThread = 0;
static bool optickLoadGameCapturing = false;
static u32 optickLoadGameNumber = 0;
static u32 optickLoadGameRenderedFrame = u32(-1);
static s64 optickLoadGameBeginTime = 0;
static s64 optickLoadGameStagesEndTime = 0;

static void SetOptickCapturePath(LPCSTR name)
{
    if (FS.path_exist("$logs$"))
        FS.update_path(optickCapturePath, "$logs$", name);
    else
        xr_strcpy(optickCapturePath, name);
}

void OptickStartupBegin(s64 entryTime, s64 earlyInitFinish)
{
    optickLoadGameMainThread = GetCurrentThreadId();
    // Core.Params (including commandline.txt) is initialized too late for this capture.
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv)
        return;
    bool requested = false;
    bool traceRequested = false;
    for (int i = 1; i < argc; ++i)
    {
        requested |= lstrcmpiW(argv[i], L"-optickstartup") == 0;
        traceRequested |= lstrcmpiW(argv[i], L"-optickstartuptrace") == 0;
        optickLoadGameEnabled |= lstrcmpiW(argv[i], L"-optickloadgame") == 0;
    }
    LocalFree(argv);
    if (!requested && !traceRequested)
        return;

    Optick::RegisterThread("X-RAY Primary thread");
    auto mode = static_cast<Optick::Mode::Type>(Optick::Mode::INSTRUMENTATION | Optick::Mode::TAGS);
    ULONG traceQueryStatus = ERROR_WMI_INSTANCE_NOT_FOUND;
    if (traceRequested)
    {
        struct
        {
            EVENT_TRACE_PROPERTIES properties;
            WCHAR loggerName[1024];
            WCHAR logFileName[MAX_PATH];
        } query{};
        query.properties.Wnode.BufferSize = sizeof(query);
        query.properties.LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
        query.properties.LogFileNameOffset = sizeof(EVENT_TRACE_PROPERTIES) + sizeof(query.loggerName);
        traceQueryStatus = QueryTraceW(0, KERNEL_LOGGER_NAMEW, &query.properties);
        // Optick's ETW backend stops an existing kernel logger before retrying.
        // Preserve other tracing sessions by requesting ETW only when none exists.
        if (traceQueryStatus == ERROR_WMI_INSTANCE_NOT_FOUND)
            mode = static_cast<Optick::Mode::Type>(mode | Optick::Mode::AUTOSAMPLING |
                Optick::Mode::SWITCH_CONTEXT | Optick::Mode::SYS_CALLS);
    }
    if (!Optick::StartCapture(mode, traceRequested ? 250 : 1000, false))
        return;
    // Apply the request now, rather than waiting for the first on_idle().
    Optick::Update();
    Optick::BeginFrame(Optick::FrameType::CPU, entryTime);
    optickStartupCapturing = true;
    optickStartupEntryTime = entryTime;

    if (traceRequested)
    {
        string_path traceSummary;
        if (traceQueryStatus == ERROR_WMI_INSTANCE_NOT_FOUND)
            xr_strcpy(traceSummary, "Requested: CPU stacks at 250 Hz, context switches and system calls");
        else if (traceQueryStatus == ERROR_SUCCESS)
            xr_strcpy(traceSummary, "Skipped: another NT Kernel Logger session is active");
        else
            xr_sprintf(traceSummary, "Skipped: NT Kernel Logger query failed (%lu)", traceQueryStatus);
        Optick::AttachSummary("Startup kernel trace", traceSummary);
    }

    // Preserve LuaJIT's first-allocation rule; record its measured interval afterwards.
    Optick::EventStorage* storage = *Optick::GetEventStorageSlotForCurrentThread();
    Optick::Event::Add(storage, Optick::EventDescription::Create("Startup.LuaJITReserve", __FILE__, __LINE__), entryTime, earlyInitFinish);
    Optick::Event::Add(storage, Optick::EventDescription::Create("Startup.OptickInitialize", __FILE__, __LINE__), earlyInitFinish, Optick::GetHighPrecisionTime());

    FILETIME creation, exit, kernel, user, now;
    if (GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user))
    {
        GetSystemTimeAsFileTime(&now);
        const s64 measuredAt = Optick::GetHighPrecisionTime();
        ULARGE_INTEGER creationTime, currentTime;
        creationTime.LowPart = creation.dwLowDateTime;
        creationTime.HighPart = creation.dwHighDateTime;
        currentTime.LowPart = now.dwLowDateTime;
        currentTime.HighPart = now.dwHighDateTime;
        const double sinceEntryMs = double(measuredAt - entryTime) * 1000.0 / Optick::GetHighPrecisionFrequency();
        optickStartupPreEntryMs = double(s64(currentTime.QuadPart) - s64(creationTime.QuadPart)) / 10000.0 - sinceEntryMs;
        if (optickStartupPreEntryMs < 0)
            optickStartupPreEntryMs = 0;
        string64 value;
        xr_sprintf(value, "%.3f", optickStartupPreEntryMs);
        Optick::AttachSummary("Startup before WinMain (approx. ms)", value);
    }
}

void OptickStartupMenuRendered()
{
    if (optickStartupCapturing && !g_pGameLevel)
        optickStartupMenuFrame = Device.dwFrame;
}

void OptickStartupFramePresented()
{
    if (!optickStartupCapturing || g_pGameLevel || optickStartupMenuFrame != Device.dwFrame)
        return;
    PROF_EVENT("Startup.FirstMenuPresent");
    const double entryToMenuMs = double(Optick::GetHighPrecisionTime() - optickStartupEntryTime) * 1000.0 / Optick::GetHighPrecisionFrequency();
    string64 value;
    xr_sprintf(value, "%.3f", entryToMenuMs);
    Optick::AttachSummary("Startup WinMain to first menu Present (ms)", value);
    xr_sprintf(value, "%.3f", optickStartupPreEntryMs + entryToMenuMs);
    Optick::AttachSummary("Startup process to first menu Present (approx. ms)", value);
    optickStartupCapturing = false;
    // Save at the next frame boundary, after scopes and secondary tasks have finished.
    optickCaptureSavePending = true;
}

void OptickLoadGameBegin(LPCSTR saveName)
{
    // Script commands may arrive on an MT task; their main-thread start/quickload event also calls here.
    if (!optickLoadGameEnabled || GetCurrentThreadId() != optickLoadGameMainThread || optickLoadGameCapturing)
        return;
    if (optickStartupCapturing || optickCaptureFramesLeft || optickCaptureSavePending || Optick::IsActive())
    {
        Msg("! [OPTICK] Cannot capture save loading: another capture is already active or pending save");
        return;
    }

    const s64 begin = Optick::GetHighPrecisionTime();
    const auto mode = static_cast<Optick::Mode::Type>(Optick::Mode::INSTRUMENTATION | Optick::Mode::TAGS);
    if (!Optick::StartCapture(mode, 1000, false))
        return;
    Optick::Update();
    Optick::BeginFrame(Optick::FrameType::CPU, begin);
    optickLoadGameCapturing = true;
    optickLoadGameBeginTime = begin;
    optickLoadGameStagesEndTime = 0;
    optickLoadGameRenderedFrame = u32(-1);

    string64 captureName;
    xr_sprintf(captureName, "MT_optick_loadgame_p%lu_n%u_t%u.opt", GetCurrentProcessId(), ++optickLoadGameNumber, Device.TimerAsync());
    SetOptickCapturePath(captureName);
    // The menu's start command also passes /single/alife/load after the save name.
    string_path name;
    strncpy_s(name, sizeof(name), saveName, _TRUNCATE);
    if (LPSTR options = strchr(name, '/'))
        *options = 0;
    Optick::AttachSummary("LoadGame save", name);
    PROF_EVENT("LoadGame.Request");
    PROF_TAG("Save", name);
    Msg("* [OPTICK] Capturing save loading through precache and first ready Present: %s", optickCapturePath);
}

void OptickLoadGameStagesFinished()
{
    if (GetCurrentThreadId() != optickLoadGameMainThread || !optickLoadGameCapturing || optickLoadGameStagesEndTime)
        return;
    optickLoadGameStagesEndTime = Optick::GetHighPrecisionTime();
    PROF_EVENT("LoadGame.StagesFinished");
    Optick::Event::Add(*Optick::GetEventStorageSlotForCurrentThread(),
        Optick::EventDescription::Create("LoadGame.LoadStages", __FILE__, __LINE__),
        optickLoadGameBeginTime, optickLoadGameStagesEndTime);
}

static void OptickLoadGameFinish(LPCSTR result)
{
    const s64 finish = Optick::GetHighPrecisionTime();
    Optick::EventStorage* storage = *Optick::GetEventStorageSlotForCurrentThread();
    Optick::Event::Add(storage, Optick::EventDescription::Create("LoadGame.Total", __FILE__, __LINE__),
        optickLoadGameBeginTime, finish);
    if (optickLoadGameStagesEndTime)
        Optick::Event::Add(storage, Optick::EventDescription::Create("LoadGame.PrecacheAndFirstFrame", __FILE__, __LINE__),
            optickLoadGameStagesEndTime, finish);
    string64 value;
    xr_sprintf(value, "%.3f", double(finish - optickLoadGameBeginTime) * 1000.0 / Optick::GetHighPrecisionFrequency());
    Optick::AttachSummary("LoadGame request to finish (ms)", value);
    Optick::AttachSummary("LoadGame result", result);
    optickLoadGameCapturing = false;
    // Match startup: dump only after frame scopes and secondary tasks have finished.
    optickCaptureSavePending = true;
}

void OptickLoadGameLevelRendered()
{
    if (optickLoadGameCapturing && optickLoadGameStagesEndTime && g_appLoaded && g_loading_events.empty() &&
        !Device.dwPrecacheFrame && g_pGameLevel && g_pGameLevel->bReady &&
        g_pGameLevel->CurrentViewEntity() && !IsMainMenuActive())
        optickLoadGameRenderedFrame = Device.dwFrame;
}

void OptickLoadGameFramePresented()
{
    if (!optickLoadGameCapturing || optickLoadGameRenderedFrame != Device.dwFrame)
        return;
    PROF_EVENT("LoadGame.FirstReadyPresent");
    // A keypress prompt may still cover the ready scene; do not include the user's wait.
    Optick::AttachSummary("LoadGame endpoint", "First ready level Present after precache; excludes keypress wait");
    OptickLoadGameFinish("Loaded");
}

void OptickLoadGameCancel(LPCSTR reason)
{
    if (!optickLoadGameCapturing)
        return;
    PROF_EVENT("LoadGame.Cancelled");
    OptickLoadGameFinish(reason);
}
#endif

CTimer FreezeTimer;
void mt_FreezeThread(void *ptr) {
	float freezetime = 0.f;
	float repeatcheck = 500.f;

	while (true)
	{
		PROF_EVENT();

		if (g_loading_events.size())
			freezetime = 25000.0f;
		else
			freezetime = 5000.0f;

		repeatcheck = 500.f;

		START_PROFILE("Check timer");
		if (FreezeTimer.GetElapsed_sec()*1000.f > freezetime)
		{
			xrLogger::FlushLog();
			repeatcheck = 5000.f;
		}
		STOP_PROFILE;

		Sleep(repeatcheck);
	}
}

void CRenderDevice::on_idle()
{
	snip_ProcessPendingActivate(); // [snip-fix:v4:pending] focus changes are handled OUTSIDE of WndProc / frame
	snip_WatchdogTick(); // [snip-fix:v3:tick]

	FreezeTimer.Start();
    frame_pacer_in_frame = false; // FrameMove may issue a loading-screen Present.

	if (!b_is_Ready)
	{
        ResetFramePacing();
		Sleep(100);
		return;
	}

#if XRCORE_PROFILER == PROFILER_OPTICK
    if (optickStartupCapturing && !optickCapturePath[0])
    {
        string64 captureName;
        xr_sprintf(captureName, "MT_optick_startup_p%lu_t%u.opt", GetCurrentProcessId(), TimerAsync());
        SetOptickCapturePath(captureName);
        Msg("* [OPTICK] Capturing startup to first main menu Present: %s", optickCapturePath);
    }

    if (!optickStartupCapturing && !optickLoadGameCapturing && optickCaptureFramesLeft == 0 && !optickCaptureSavePending && psOptickCaptureFrames > 0)
    {
        const u32 frameCount = u32(psOptickCaptureFrames);
        psOptickCaptureFrames = 0;

        string64 captureName;
        xr_sprintf(captureName, "MT_optick_f%u_t%u_%u_frames.opt", dwFrame + 1, TimerAsync(), frameCount);
        const auto mode = static_cast<Optick::Mode::Type>(Optick::Mode::INSTRUMENTATION | Optick::Mode::TAGS);
        if (Optick::StartCapture(mode, 1000, false))
        {
            SetOptickCapturePath(captureName);
            optickCaptureFramesLeft = frameCount;
            Msg("* [OPTICK] Capturing %u frames to %s", frameCount, optickCapturePath);
        }
        else
            Msg("! [OPTICK] Cannot start optick_do: another capture is already active");
    }

    if (optickCaptureSavePending)
        PROF_STOP_CAPTURE(false);
#endif

    // End the completed frame and apply StopCapture before dumping its event storage.
    PROF_FRAME("X-RAY Primary thread");

#if XRCORE_PROFILER == PROFILER_OPTICK
    if (optickCaptureSavePending)
    {
        PROF_SAVE_CAPTURE(optickCapturePath);
        optickCaptureSavePending = false;
        Msg("* [OPTICK] Capture saved: %s", optickCapturePath);
    }
    // Loading frames may return early; save only at the next frame boundary.
    if (optickCaptureFramesLeft > 0 && --optickCaptureFramesLeft == 0)
        optickCaptureSavePending = true;
#endif

#ifdef DEDICATED_SERVER
    u32 FrameStartTime = TimerGlobal.GetElapsed_ms();
#endif

	START_PROFILE("Set stat gathering");
	if (psDeviceFlags.test(rsStatistic))
		g_bEnableStatGather = TRUE;
	else g_bEnableStatGather = FALSE;
	STOP_PROFILE;

	if (g_loading_events.size())
	{
		{
			PROF_EVENT("Loading...");
			if (g_loading_events.front()())
				g_loading_events.pop_front();
		}
		PROF_EVENT("LoadDraw");
		pApp->LoadDraw();
		return;
	}

	if (!Device.dwPrecacheFrame && !g_SASH.IsBenchmarkRunning() && g_bLoaded)
	{
		PROF_EVENT("Start xrSASH Benchmark");
		g_SASH.StartBenchmark();
	}

	if (Device.ModelDefferClear)
	{
		Device.ModelDefferClear();
	}

	{
		PROF_EVENT("seqParallelBeforRender");
		xrCriticalSectionGuard guard(&Device.seqParallelBeforRenderCS);

		// A callback invoked here can destroy an object that owns a particle
		// group, and PS::CParticleGroup::SItem::~SItem cancels its own pending
		// entry in this very vector. That cancellation clears the entry in
		// place instead of erasing it, so the vector never changes size while
		// we walk it. Skip the cleared entries; the clear() below drops them.
		// Index by position and copy each delegate before invoking it, so an
		// entry appended by a callback is still handled safely.
		for (size_t it = 0; it < Device.seqParallelBeforRender.size(); ++it)
		{
			auto Callback = Device.seqParallelBeforRender[it];
			if (Callback)
				Callback();
		}

		Device.seqParallelBeforRender.clear();
	}

	FrameMove();
    BeginLuaGCFrame();
    if (dwPrecacheFrame) ResetFramePacing();
    else BeginFramePacing();

    if (g_pGamePersistent != nullptr)
    {
        PROF_EVENT("Update Particles");
        g_pGamePersistent->UpdateParticles();
    }
    secondary_tasks.run(&XRay::Engine::PreRenderThread);

	// Precache
	if (dwPrecacheFrame)
	{
		PROF_EVENT("Precache frame");
		float factor = float(dwPrecacheFrame) / float(dwPrecacheTotal);
		float angle = PI_MUL_2 * factor;
		vCameraDirection.set(_sin(angle), 0, _cos(angle));
		vCameraDirection.normalize();
		vCameraTop.set(0, 1, 0);
		vCameraRight.crossproduct(vCameraTop, vCameraDirection);

		mView.build_camera_dir(vCameraPosition, vCameraDirection, vCameraTop);
	}

	// Matrices
	START_PROFILE("Matrices");
	mFullTransform.mul(mProject, mView);
	mFullTransformHud.mul(mProjectHud, mView);
	mFullTransformCam.mul(mProjectCam, mView);
	m_pRender->SetCacheXform(mView, mProject);

	mViewHud_prev = mViewHud;
	mProjectHud_prev = mProjectHud;
	mFullTransformHud_prev = mFullTransformHud;
	mViewCam_prev = mViewCam;
	mProjectCam_prev = mProjectCam;
	mFullTransformCam_prev = mFullTransformCam;

	// Previous frame data -- 
	mView_prev = mView_saved;
	mProject_prev = mProject_saved;
	mFullTransform_prev = mFullTransform_saved; // Unused?

	m_pRender->SetCacheXform_prev(mView_prev, mProject_prev);

	mProjectHud.build_projection(deg2rad(psHUD_FOV * 83.f), fASPECT, R_VIEWPORT_NEAR, g_pGamePersistent->Environment().CurrentEnv->far_plane);
	mProjectCam.build_projection(deg2rad(83.f), fASPECT, R_VIEWPORT_NEAR, g_pGamePersistent->Environment().CurrentEnv->far_plane);
	
	mViewHud.set(mView);
	mViewCam.set(mView);
	mFullTransformHud.mul(mProjectHud, mViewHud);
	mFullTransformCam.mul(mProjectCam, mViewCam);

	// Save previous frame grass benders data
	IGame_Persistent::grass_data& GData = g_pGamePersistent->grass_shader_data;

	GData.prev_pos[0].set(Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z, -1);
	GData.prev_dir[0].set(0.0f, -99.0f, 0.0f, 1.0f);

	for (int pBend = 1; pBend < _min(16, ps_ssfx_grass_interactive.y + 1); pBend++)
	{
		GData.prev_pos[pBend].set(GData.pos[pBend].x, GData.pos[pBend].y, GData.pos[pBend].z, GData.radius_curr[pBend]);
		GData.prev_dir[pBend].set(GData.dir[pBend].x, GData.dir[pBend].y, GData.dir[pBend].z, GData.str[pBend]);
	}

	// Save wind animation position
	wind_anim_prev = wind_anim_saved;
	wind_anim_saved = g_pGamePersistent->Environment().wind_anim;

	//RCache.set_xform_view ( mView );
	//RCache.set_xform_project ( mProject );
	D3DXMatrixInverse((D3DXMATRIX*)&mInvFullTransform, 0, (D3DXMATRIX*)&mFullTransform);

	vCameraPosition_saved = vCameraPosition;
	mFullTransform_saved = mFullTransform;
	mView_saved = mView;
	mProject_saved = mProject;

	STOP_PROFILE;

    // TODO: Try to move this upper
    secondary_tasks.run(&XRay::Engine::PreRenderPostTransformsThread);
	if (mt_calc_bones)
		secondary_tasks.run(&XRay::Engine::CalculateBonesThread);
	else
		XRay::Engine::CalculateBonesThread();

	Device.isRendering = true;
	Device.LuaGCDone = false;
	Device.LuaGCCount = 0;

	StartGameLogic();
	


#ifndef DEDICATED_SERVER
	Statistic->RenderTOTAL_Real.FrameStart();
	Statistic->RenderTOTAL_Real.Begin();

	if (b_is_Active && Begin())
	{
		START_PROFILE("Process seqRender");
		seqRender.Process(rp_Render);
		STOP_PROFILE;

		if (psDeviceFlags.test(rsCameraPos) || psDeviceFlags.test(rsStatistic) || Statistic->errors.size())
		{
			PROF_EVENT("Draw statistics");
			Statistic->Show();
		}

		End();
	}
	Statistic->RenderTOTAL_Real.End();
	Statistic->RenderTOTAL_Real.FrameEnd();
	Statistic->RenderTOTAL.accum = Statistic->RenderTOTAL_Real.accum;
#endif 
	Device.isRendering = false;
    StopLuaGCWindow(LuaGCStopReason::FrameBarrier);

    {
        PROF_EVENT("Frame task barrier");
        JoinGameLogic();
        secondary_tasks.wait();
    }

    FinishLuaGCFrame();

	if (psLua_ParallelGC_debug && psLua_ParallelGC && Device.LuaGCDebug)
	{
		Device.LuaGCDebug();
	}

#ifdef DEDICATED_SERVER
    u32 FrameEndTime = TimerGlobal.GetElapsed_ms();
    u32 FrameTime = (FrameEndTime - FrameStartTime);
    u32 DSUpdateDelta = 1000 / g_svDedicateServerUpdateReate;
    if (FrameTime < DSUpdateDelta)
        Sleep(DSUpdateDelta - FrameTime);
#endif
	if (!b_is_Active)
		Sleep(30);
}

#ifdef INGAME_EDITOR
void CRenderDevice::message_loop_editor()
{
    m_editor->run();
    m_editor_finalize(m_editor);
    xr_delete(m_engine);
}
#endif // #ifdef INGAME_EDITOR

void CRenderDevice::Screenshot()
{
	PROF_EVENT();
	Render->Screenshot();
}

void CRenderDevice::message_loop()
{
#ifdef INGAME_EDITOR
    if (editor())
    {
        message_loop_editor();
        return;
    }
#endif
	MSG msg;
	PeekMessage(&msg, NULL, 0U, 0U, PM_NOREMOVE);
	while (msg.message != WM_QUIT)
	{
		if (PeekMessage(&msg, NULL, 0U, 0U, PM_REMOVE))
		{
			TranslateMessage(&msg);
			DispatchMessage(&msg);
			continue;
		}
		on_idle();
	}
}

void mt_DiscordThread(void*)
{
	while (true)
	{
		if (!pApp)
		{
			Msg("[Discord] pApp destroyed, killing thread");
			return;
		}

		//Discord
		if (use_discord && psDeviceFlags2.test(rsDiscord))
		{
			START_PROFILE("Discord");
			discord_core->RunCallbacks();
			updateDiscordPresence();
			STOP_PROFILE;
			Sleep(int(discord_update_rate * 1000));
		}
		else
		{
			Sleep(1000); // Sleep for 1 second if Discord is not used or disabled
		}
	}
}

void CRenderDevice::Run()
{
    // Retain main-thread registration when PPL executes a nested task during wait().
    PROF_THREAD("X-RAY Primary thread");
    START_PROFILE("Startup.MainLoopInitialize");
	// DUMP_PHASE;
	g_bLoaded = FALSE;
	Log("Starting engine...");
	thread_name("X-RAY Primary thread");
	// Startup timers and calculate timer delta
	dwTimeGlobal = 0;
	Timer_MM_Delta = 0;
	{
		u32 time_mm = timeGetTime();
		while (timeGetTime() == time_mm); // wait for next tick
		u32 time_system = timeGetTime();
		u32 time_local = TimerAsync();
		Timer_MM_Delta = time_system - time_local;
	}

	// Start extra threads
	thread_spawn(mt_FreezeThread, "Freeze detecting thread", 0, 0);
	thread_spawn(mt_DiscordThread, "X-RAY Discord thread", 0, 0);

	// Message cycle
	seqAppStart.Process(rp_AppStart);

	//m_pRender->ClearTarget();
	SetForegroundWindow(m_hWnd);
    STOP_PROFILE;
	message_loop();

    ShutdownLuaGCWorker();
	secondary_tasks.wait();
	seqAppEnd.Process(rp_AppEnd);

	secondary_tasks.wait();
#if XRCORE_PROFILER == PROFILER_OPTICK
    OptickLoadGameCancel("Quit");
    if (optickCaptureSavePending)
    {
        PROF_STOP_CAPTURE();
        PROF_SAVE_CAPTURE(optickCapturePath);
        optickCaptureSavePending = false;
        Msg("* [OPTICK] Capture saved: %s", optickCapturePath);
    }
#endif
	ParticleWorkerCallback.clear();
}

u32 app_inactive_time = 0;
u32 app_inactive_time_start = 0;

void CRenderDevice::FrameMove()
{
	PROF_EVENT("Render: Frame Move");
	if (::Sound) ::Sound->publish_device_state(g_pGameLevel && g_pGameLevel->bReady && !dwPrecacheFrame && g_appLoaded);

	if (InterlockedExchange(&g_monitor_list_dirty, 0))
		refresh_vid_monitor_list();

	dwFrame++;
	Core.dwFrame = dwFrame;
	renderdoc_poll_captures();
	dwTimeContinual = TimerMM.GetElapsed_ms() - app_inactive_time;
	if (psDeviceFlags.test(rsConstantFPS))
	{
		PROF_EVENT("Constant FPS");

		fTimeDelta = 0.033f;
		fTimeGlobal += 0.033f;
		dwTimeDelta = 33;
		dwTimeGlobal += 33;
	}
	else
	{
		PROF_EVENT("Timer FPS");

		float fPreviousFrameTime = Timer.GetElapsed_sec();
		Timer.Start();

		fTimeDelta = fPreviousFrameTime;

		if (fTimeDelta > 0.1f)
			fTimeDelta = 0.1f;
		if (fTimeDelta <= 0.f)
			fTimeDelta = EPS_S;

		if (Paused())
			fTimeDelta = 0.0f;

		fTimeGlobal = TimerGlobal.GetElapsed_sec();
		u32 _old_global = dwTimeGlobal;
		dwTimeGlobal = TimerGlobal.GetElapsed_ms();

		dwTimeDelta = Paused() ? 0 : (dwTimeGlobal - _old_global);
	}

	// Frame move
	Statistic->EngineTOTAL.Begin();

	ShaderBus::frame_latch();
	
	START_PROFILE("Process seqFrame");
	Device.seqFrame.Process(rp_Frame);
	STOP_PROFILE;
	
	g_bLoaded = TRUE;
	
	Statistic->EngineTOTAL.End();
}

ENGINE_API BOOL bShowPauseString = TRUE;

void CRenderDevice::Pause(BOOL bOn, BOOL bTimer, BOOL bSound, LPCSTR reason)
{
	PROF_EVENT();

	static int snd_emitters_ = -1;

	if (g_bBenchmark)
		return;
#ifndef DEDICATED_SERVER
	if (bOn)
	{
		if (!Paused())
			bShowPauseString =
#ifdef INGAME_EDITOR
                editor() ? FALSE :
#endif // #ifdef INGAME_EDITOR
#ifdef DEBUG
                !xr_strcmp(reason, "li_pause_key_no_clip") ? FALSE :
#endif // DEBUG
				TRUE;

		if (bTimer && (!g_pGamePersistent || g_pGamePersistent->CanBePaused()))
		{
			g_pauseMngr().Pause(true);
#ifdef DEBUG
            if (!xr_strcmp(reason, "li_pause_key_no_clip"))
                TimerGlobal.Pause(FALSE);
#endif // DEBUG
		}

		if (bSound && ::Sound)
		{
			snd_emitters_ = ::Sound->pause_emitters(true);
#ifdef DEBUG
			// Log("snd_emitters_[true]",snd_emitters_);
#endif // DEBUG
		}
	}
	else
	{
		if (bTimer && g_pauseMngr().Paused())
		{
			fTimeDelta = EPS_S;
			g_pauseMngr().Pause(false);
			Timer.Start(); 
		}

		if (bSound)
		{
			if (snd_emitters_ > 0) //avoid crash
			{
				snd_emitters_ = ::Sound->pause_emitters(false);
#ifdef DEBUG
				// Log("snd_emitters_[false]",snd_emitters_);
#endif
			}
			else
			{
#ifdef DEBUG
                Log("Sound->pause_emitters underflow");
#endif
			}
		}
	}

#endif
}

bool CRenderDevice::Paused()
{
	return g_pauseMngr().Paused();
}

// [snip-fix:v3:helper-begin]
// Screenshot tools (PrintScreen, Win+Shift+S, Snipping Tool, Xbox Game Bar, 3rd-party tools) steal the
// foreground from the exclusive-fullscreen window. Without special handling WM_ACTIVATE(INACTIVE) ends in
// CHW::OnAppDeactivate() -> SetFullscreenState(FALSE) + ShowWindow(SW_MINIMIZE), i.e. the game is minimized.
//
// v3 strategy
//  1. A deactivation caused by a screenshot tool (process allow-list OR screenshot hotkey pressed recently)
//     enters HOLD: the game keeps rendering, input is released, the cursor is visible. Nothing is minimized.
//  2. snip_WatchdogTick() (every frame from on_idle) supervises HOLD:
//       - focus is ours again              -> leave HOLD, re-acquire input (WM_ACTIVATE may never arrive)
//       - focus "in transit" (desktop / taskbar right after the overlay closed) -> pull focus back to the game
//       - focus went to another application or timeout -> regular hard deactivation (identical to Alt+Tab)
//  3. CHW::ValidateExclusiveState() re-enters exclusive mode if the OS silently dropped it meanwhile.
namespace snip_fix
{
	enum EState { sIdle = 0, sHold = 1 };

	static EState state = sIdle;
	static bool   force_deactivate = false; // set while the watchdog performs the regular deactivation
	static bool   cursor_shown = false;     // keeps ShowCursor() balanced

	static u32 hold_started = 0;
	static u32 last_seen = 0;               // last time we saw a screenshot tool / hotkey
	static u32 last_poll = 0;
	static u32 last_reclaim = 0;
	static u32 own_focus_since = 0;
	static u32 reclaim_count = 0;           // [v4] bounded number of focus reclaims per HOLD

	static bool chord_armed = false;
	static u32  chord_time = 0;

	static const u32  k_poll_ms            = 50;
	static const u32  k_grace_ms           = 1200;
	static const u32  k_chord_window_ms    = 2500;
	static const u32  k_tool_hold_max_ms   = 20000;
	static const u32  k_reclaim_window_ms  = 3000;
	static const u32  k_reclaim_interval   = 300;
	static const u32  k_reclaim_max        = 4;
	static const u32  k_own_focus_ms       = 300;
	static const bool k_use_hotkeys        = true;

	// kind 1 = capture overlay itself (selection UI, we wait as long as it exists)
	// kind 2 = other tools (hold is capped by k_tool_hold_max_ms)
	struct SProc { const char* name; int kind; };
	static const SProc k_procs[] =
	{
		{ "ScreenClippingHost.exe", 1 },
		{ "SnippingTool.exe", 2 },
		{ "ScreenSketch.exe", 2 },
		{ "SnipAndSketch.exe", 2 },
		{ "ShellExperienceHost.exe", 2 },
		{ "GameBar.exe", 2 },
		{ "GameBarFTServer.exe", 2 },
		{ "GameBarPresenceWriter.exe", 2 },
		{ "XboxGameBarWidgets.exe", 2 },
		{ "GameOverlayUI.exe", 2 },
		{ "gameoverlayui64.exe", 2 },
		{ "NVIDIA Overlay.exe", 2 },
		{ "NVIDIA Share.exe", 2 },
		{ "RadeonSoftware.exe", 2 },
		{ "ShareX.exe", 2 },
		{ "Lightshot.exe", 2 },
		{ "Greenshot.exe", 2 },
		{ "PicPick.exe", 2 },
		{ "Snipaste.exe", 2 },
		{ "PixPin.exe", 2 },
		{ "Gyazo.exe", 2 },
		{ "Flameshot.exe", 2 },
		{ "FSCapture.exe", 2 },
		{ "Monosnap.exe", 2 },
	};

	static int process_kind(DWORD pid)
	{
		HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
		if (!hProc)
			return 0;

		char path[MAX_PATH] = {};
		DWORD size = MAX_PATH;
		int kind = 0;

		if (QueryFullProcessImageNameA(hProc, 0, path, &size))
		{
			const char* name = strrchr(path, '\\');
			name = name ? name + 1 : path;

			for (const SProc& p : k_procs)
			{
				if (_stricmp(name, p.name) == 0)
				{
					kind = p.kind;
					break;
				}
			}
		}

		CloseHandle(hProc);
		return kind;
	}

	// 0 = not a tool, 1 = capture overlay, 2 = other tool
	static int window_kind(HWND hWnd)
	{
		if (!hWnd || hWnd == Device.m_hWnd)
			return 0;

		DWORD pid = 0;
		GetWindowThreadProcessId(hWnd, &pid);
		if (!pid || pid == GetCurrentProcessId())
			return 0;

		static DWORD c_pid = 0;
		static int   c_kind = 0;
		static u32   c_time = 0;

		const u32 now = GetTickCount();
		if (pid == c_pid && (now - c_time) < 1000)
			return c_kind;

		c_pid = pid;
		c_kind = process_kind(pid);
		c_time = now;
		return c_kind;
	}

	static int merge_kind(int a, int b)
	{
		if (a == 1 || b == 1)
			return 1;
		return a ? a : b;
	}

	static bool key_down(int vk)
	{
		return (GetAsyncKeyState(vk) & 0x8000) != 0;
	}

	static bool chord_down()
	{
		if (!k_use_hotkeys)
			return false;

		// PrintScreen (also Alt/Ctrl/Win + PrintScreen)
		if (key_down(VK_SNAPSHOT))
			return true;

		const bool win = key_down(VK_LWIN) || key_down(VK_RWIN);
		if (!win)
			return false;

		if (key_down('G'))                         // Win+G  : Game Bar
			return true;
		if (key_down(VK_SHIFT) && key_down('S'))   // Win+Shift+S : Snipping overlay
			return true;

		return false;
	}

	static void poll_hotkeys(u32 now)
	{
		if (chord_down())
		{
			chord_armed = true;
			chord_time = now;
		}
	}

	static bool chord_recent(u32 now)
	{
		return chord_armed && (now - chord_time) < k_chord_window_ms;
	}

	// Foreground is NULL (windows switching) or the shell (desktop / taskbar): focus is "in transit".
	static bool focus_in_transit(HWND hWnd)
	{
		if (!hWnd)
			return true;

		char cls[64] = {};
		GetClassNameA(hWnd, cls, sizeof(cls));
		return _stricmp(cls, "Shell_TrayWnd") == 0 ||
		       _stricmp(cls, "Shell_SecondaryTrayWnd") == 0 ||
		       _stricmp(cls, "Progman") == 0 ||
		       _stricmp(cls, "WorkerW") == 0;
	}

	// [v4] AttachThreadInput() to the foreground thread (explorer / overlay) can block the game thread forever
	// when that thread is busy or hung -> "game froze when returning". Plain SetForegroundWindow is enough here,
	// and a minimised window is NEVER restored behind the user's back (the user did that on purpose).
	static void reclaim_focus(HWND hWnd)
	{
		if (!hWnd || IsIconic(hWnd))
			return;

		BringWindowToTop(hWnd);
		SetForegroundWindow(hWnd);
	}

	static void enter_hold(u32 now, int kind)
	{
		state = sHold;
		hold_started = now;
		last_seen = now;
		last_poll = now;
		last_reclaim = 0;
		reclaim_count = 0;
		own_focus_since = 0;

		if (!cursor_shown)
		{
			ShowCursor(TRUE);
			cursor_shown = true;
		}
		ClipCursor(NULL);
		Msg("* [snip-fix] HOLD: screenshot tool took focus (kind=%d)", kind);
	}

	static void leave_hold()
	{
		state = sIdle;
		own_focus_since = 0;

		if (cursor_shown)
		{
			ShowCursor(FALSE);
			cursor_shown = false;
		}
	}

	static void clip_cursor_to_window()
	{
		if (!Device.m_hWnd)
			return;

		RECT winRect;
		GetClientRect(Device.m_hWnd, &winRect);
		MapWindowPoints(Device.m_hWnd, nullptr, reinterpret_cast<LPPOINT>(&winRect), 2);
		ClipCursor(&winRect);
	}
}

// Leaves HOLD and performs the regular deactivation (the game gets minimized like on Alt+Tab).
static void snip_HardDeactivate()
{
	Msg("* [snip-fix] HOLD finished without focus coming back -> regular deactivation");
	snip_fix::leave_hold();

	snip_fix::force_deactivate = true;
	Device.OnWM_Activate(MAKEWPARAM(WA_INACTIVE, 0), 0);
	snip_fix::force_deactivate = false;
}

// Called every frame from on_idle().
static void snip_WatchdogTick()
{
	using namespace snip_fix;

	const u32 now = GetTickCount();

	if (g_screenmode != 2)
	{
		// Display mode was switched while holding: give input back and forget about it.
		if (state == sHold)
		{
			leave_hold();
			if (pInput)
				pInput->OnAppActivate();
		}
		return;
	}

	if (Device.b_is_Active || state == sHold)
		poll_hotkeys(now);

	if (state != sHold)
		return;

	if ((now - last_poll) < k_poll_ms)
		return;
	last_poll = now;

	const HWND wnd = Device.m_hWnd;
	const HWND fg = GetForegroundWindow();

	// Focus is ours again, but WM_ACTIVATE did not (yet) arrive: restore manually.
	if (fg && fg == wnd)
	{
		if (!own_focus_since)
			own_focus_since = now ? now : 1;

		if ((now - own_focus_since) >= k_own_focus_ms)
		{
		Msg("* [snip-fix] focus is back (no WM_ACTIVATE) -> restoring");
			Device.OnWM_Activate(MAKEWPARAM(WA_ACTIVE, 0), 0);
		}
		return;
	}
	own_focus_since = 0;

	// [v4] the window was minimised while holding (user pressed minimise / Win+D): do not fight, deactivate now.
	if (IsIconic(wnd))
	{
		snip_HardDeactivate();
		return;
	}

	const int kind = window_kind(fg);
	if (kind == 1)
	{
		last_seen = now;
		hold_started = now; // the selection overlay may stay as long as the user needs
	}
	else if (kind == 2 || chord_recent(now))
	{
		last_seen = now;
	}

	if ((now - hold_started) >= k_tool_hold_max_ms)
	{
		snip_HardDeactivate();
		return;
	}

	// Overlay is gone and the focus has not returned yet: desktop / taskbar / nobody. Pull it back.
	if (focus_in_transit(fg) && (now - last_seen) < k_reclaim_window_ms && reclaim_count < k_reclaim_max)
	{
		if ((now - last_reclaim) >= k_reclaim_interval)
		{
			last_reclaim = now;
			++reclaim_count;
			reclaim_focus(wnd);
		}
		return;
	}

	if ((now - last_seen) < k_grace_ms)
		return;

	snip_HardDeactivate();
}
// [snip-fix:v3:helper-end]

// [snip-fix:v4:queue-begin]
// WM_ACTIVATE is delivered synchronously from inside DXGI (SetFullscreenState / ResizeBuffers / ShowWindow /
// Present) and from inside the frame while worker threads (game logic, bones, particles, Lua GC) are running.
// Doing the real work (swap chain leave/enter fullscreen, Device.Pause, seqAppActivate...) right in WndProc
// causes re-entrancy (minimise/restore several times within a minute) and DXGI deadlocks -> hang -> crash.
// So WndProc only records the LAST activation request; on_idle() performs it between frames.
static bool   s_act_pending = false;
static WPARAM s_act_wParam = 0;
static LPARAM s_act_lParam = 0;
static bool   s_act_running = false;

ENGINE_API bool snip_ActivatePending()
{
	return s_act_pending || s_act_running;
}

ENGINE_API void snip_QueueActivate(WPARAM wParam, LPARAM lParam)
{
	s_act_wParam = wParam;
	s_act_lParam = lParam;
	s_act_pending = true;
}

static void snip_ProcessPendingActivate()
{
	if (!s_act_pending || s_act_running)
		return;

	if (!Device.b_is_Ready || !pInput)
		return; // device is being reset / not created yet: keep the request

	s_act_pending = false;
	s_act_running = true;
	const WPARAM w = s_act_wParam;
	const LPARAM l = s_act_lParam;
	Device.OnWM_Activate(w, l);
	s_act_running = false;
}
// [snip-fix:v4:queue-end]

void CRenderDevice::OnWM_Activate(WPARAM wParam, LPARAM lParam)
{
	// Window activation messages can arrive before input creation or after its destruction.
	if (!pInput)
		return;

	u16 fActive = LOWORD(wParam);
	BOOL fMinimized = (BOOL)HIWORD(wParam);
	BOOL bActive = ((fActive != WA_INACTIVE) && (!fMinimized)) ? TRUE : FALSE;

	// [snip-fix:v3:hook-begin]
	// Exclusive fullscreen only: a screenshot tool must not minimize the game.
	if (g_screenmode == 2 && !snip_fix::force_deactivate)
	{
		const u32 now = GetTickCount();
		snip_fix::poll_hotkeys(now);

		if (!bActive)
		{
			if (snip_fix::state == snip_fix::sHold)
			{
				if (!fMinimized)
				{
					// Another deactivation while already holding: keep waiting.
					snip_fix::last_seen = now;
					return;
				}

				// Somebody really minimized the window: abandon HOLD, regular deactivation follows below.
				snip_fix::leave_hold();
			}
			else if (!fMinimized && Device.b_is_Active)
			{
				const HWND hTarget = reinterpret_cast<HWND>(lParam);
				const int kind = snip_fix::merge_kind(snip_fix::window_kind(hTarget),
				                                       snip_fix::window_kind(GetForegroundWindow()));

				if (kind != 0 || snip_fix::chord_recent(now))
				{
					snip_fix::enter_hold(now, kind);
					pInput->OnAppDeactivate();
					return;
				}
			}
		}
		else if (snip_fix::state == snip_fix::sHold)
		{
			snip_fix::leave_hold();
			snip_fix::clip_cursor_to_window();
			pInput->OnAppActivate();
			return;
		}
	}
	// [snip-fix:v3:hook-end]

	if (psDeviceFlags2.test(rsAlwaysActive) && g_screenmode != 2)
	{
		Device.b_is_Active = TRUE;

		if (Device.b_hide_cursor != bActive)
		{
			Device.b_hide_cursor = bActive;

			if (Device.b_hide_cursor)
			{
				ShowCursor(FALSE);
				if (m_hWnd)
				{
					RECT winRect;
					GetClientRect(m_hWnd, &winRect);
					MapWindowPoints(m_hWnd, nullptr, reinterpret_cast<LPPOINT>(&winRect), 2);
					ClipCursor(&winRect);
				}
				pInput->OnAppActivate();
			}
			else
			{
				ShowCursor(TRUE);
				ClipCursor(NULL);
				pInput->OnAppDeactivate();
			}
		}

		return;
	}

	if (bActive != Device.b_is_Active)
	{
		Device.b_is_Active = bActive;

		if (Device.b_is_Active)
		{
			Device.seqAppActivate.Process(rp_AppActivate);
			app_inactive_time += TimerMM.GetElapsed_ms() - app_inactive_time_start;

#ifndef DEDICATED_SERVER
# ifdef INGAME_EDITOR
            if (!editor())
# endif // #ifdef INGAME_EDITOR
			ShowCursor(FALSE);
			if (m_hWnd)
			{
				RECT winRect;
				GetClientRect(m_hWnd, &winRect);
				MapWindowPoints(m_hWnd, nullptr, reinterpret_cast<LPPOINT>(&winRect), 2);
				ClipCursor(&winRect);
			}
#endif // #ifndef DEDICATED_SERVER
		}
		else
		{
			app_inactive_time_start = TimerMM.GetElapsed_ms();
			Device.seqAppDeactivate.Process(rp_AppDeactivate);
			ShowCursor(TRUE);
			ClipCursor(NULL);
		}
	}
}

void CRenderDevice::AddSeqFrame(pureFrame* f, bool mt)
{
	PROF_EVENT();

	if (mt)
		seqFrameMT.Add(f, REG_PRIORITY_HIGH);
	else
		seqFrame.Add(f, REG_PRIORITY_LOW);
}

void CRenderDevice::RemoveSeqFrame(pureFrame* f)
{
	PROF_EVENT();

	seqFrameMT.Remove(f);
	seqFrame.Remove(f);
}

CLoadScreenRenderer::CLoadScreenRenderer()
	: b_registered(false)
{
}

void CLoadScreenRenderer::start(bool b_user_input)
{
	PROF_EVENT();

	Device.seqRender.Add(this, 0);
	b_registered = true;
	b_need_user_input = b_user_input;
}

void CLoadScreenRenderer::stop()
{
	PROF_EVENT();

	if (!b_registered)
		return;
	Device.seqRender.Remove(this);
	pApp->destroy_loading_shaders();
	b_registered = false;
	b_need_user_input = false;
}

void CLoadScreenRenderer::OnRender()
{
	PROF_EVENT();

	pApp->load_draw_internal();
}

void CRenderDevice::CSecondVPParams::SetSVPActive(bool bState) //--#SM+#-- +SecondVP+
{
	isActive = bState;
	if (g_pGamePersistent != NULL)
		g_pGamePersistent->m_pGShaderConstants->m_blender_mode.z = (isActive ? 1.0f : 0.0f);
}

bool CRenderDevice::CSecondVPParams::IsSVPFrame() //--#SM+#-- +SecondVP+
{
	return IsSVPActive() && Device.dwFrame % frameDelay == 0;
}
