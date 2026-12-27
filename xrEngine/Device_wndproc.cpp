#include "stdafx.h"
#include "MonitorList.h"

// [snip-fix:v4]
extern ENGINE_API void snip_QueueActivate(WPARAM wParam, LPARAM lParam);

bool CRenderDevice::on_message(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, LRESULT& result)
{
	switch (uMsg)
	{
	case WM_SYSKEYDOWN:
		{
			return true;
		}
	case WM_ACTIVATE:
		{
#ifdef INGAME_EDITOR
			if (editor())
			{
				Device.b_is_Active = TRUE;
				break;
			}
#endif
			if (LOWORD(wParam) == WA_INACTIVE && !Device.b_is_Ready)
			{
				result = 0;
				return true;
			}

			// [snip-fix:v4] never touch the swap chain / pause / input from inside WndProc: defer to on_idle()
			snip_QueueActivate(wParam, lParam);
			return (false);
		}
	case WM_SETCURSOR:
		{
#ifdef INGAME_EDITOR
			if (editor())
				break;
#endif
			result = 1;
			return (true);
		}
	case WM_SYSCOMMAND:
		{
#ifdef INGAME_EDITOR
			if (editor())
				break;
#endif

			UINT command = wParam & 0xFFF0;
			if (command == SC_MINIMIZE)
			{
				result = 0;
				return true;
			}

			if (!Device.b_is_Ready)
			{
				switch (command)
				{
				case SC_MOVE:
				case SC_SIZE:
				case SC_MAXIMIZE:
				case SC_MONITORPOWER:
				case SC_RESTORE:
					result = 1;
					return true;
				}
			}
			return (false);
		}
	case WM_CLOSE:
		{
			Engine.Event.Defer("KERNEL:disconnect");
			Engine.Event.Defer("KERNEL:quit");
#ifdef INGAME_EDITOR
			if (editor())
				break;
#endif
			result = 0;
			return (true);
		}
	case WM_HOTKEY:
	case WM_SYSCHAR:
		result = 0;
		return true;

	case WM_CHAR:
		Device.imgui().InputChar(wParam);
		return false;

	case WM_INPUTLANGCHANGE:
		Device.imgui().UpdateInputLang();
		return false;

	case WM_DISPLAYCHANGE:
		Device.ResetFramePacing();
		InterlockedExchange(&g_monitor_list_dirty, 1);
		return false;
	}

	return (false);
}

//-----------------------------------------------------------------------------
// Name: WndProc()
// Desc: Static msg handler which passes messages to the application class.
//-----------------------------------------------------------------------------
LRESULT CALLBACK WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	LRESULT result;
	if (Device.on_message(hWnd, uMsg, wParam, lParam, result))
		return (result);

	return (DefWindowProc(hWnd, uMsg, wParam, lParam));
}