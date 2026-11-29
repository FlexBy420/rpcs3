#include "stdafx.h"
#include "GSFrameBase.h"
#include "Emu/system_config.h"

atomic_t<bool> g_game_window_focused = false;
atomic_t<bool> g_frontend_home_menu_open = false;
atomic_t<bool> g_frontend_big_picture_game = false;
atomic_t<bool> g_frontend_reads_input = false;

bool is_input_allowed()
{
	return g_game_window_focused || g_frontend_home_menu_open || g_frontend_reads_input || g_cfg.io.background_input_enabled;
}
