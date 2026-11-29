#include "stdafx.h"
#include "shader_loading_dialog_native.h"
#include "../overlay_manager.h"
#include "../overlay_message_dialog.h"
#include "Emu/RSX/RSXThread.h"
#include "Emu/System.h"
#include "Emu/Cell/ErrorCodes.h"

namespace rsx
{
	shader_loading_progress g_shader_loading_progress{};

	shader_loading_dialog_native::shader_loading_dialog_native(rsx::thread* ptr)
		: owner(ptr)
	{
	}

	shader_loading_dialog_native::~shader_loading_dialog_native()
	{
		if (std::exchange(m_active, false))
		{
			g_shader_loading_progress.set_skip_flag(nullptr);
			g_shader_loading_progress.active--;
		}
	}

	void shader_loading_dialog_native::create(const std::string& msg, const std::string&/* title*/)
	{
		{
			std::lock_guard lock(g_shader_loading_progress.mutex);
			g_shader_loading_progress.text = msg;
			g_shader_loading_progress.message = {};
		}

		for (u32 i = 0; i < 2; i++)
		{
			g_shader_loading_progress.value[i] = 0;
			g_shader_loading_progress.limit[i] = 0;
		}

		if (!std::exchange(m_active, true))
		{
			g_shader_loading_progress.active++;
		}

		MsgDialogType type = {};
		type.se_mute_on     = true;
		type.disable_cancel = true;
		type.progress_bar_count = 2;

		dlg = g_fxo->get<rsx::overlays::display_manager>().create<rsx::overlays::message_dialog>(true);
		dlg->progress_bar_set_taskbar_index(-1);
		dlg->show(false, msg, type, msg_dialog_source::shader_loading, [](s32 status)
		{
			if (status != CELL_OK)
			{
				rsx_log.notice("Aborted shader loading dialog");
				Emu.Kill(false);
			}
		});
	}

	void shader_loading_dialog_native::update_msg(u32 index, std::string msg)
	{
		if (index < 2)
		{
			std::lock_guard lock(g_shader_loading_progress.mutex);
			g_shader_loading_progress.message[index] = msg;
		}

		dlg->progress_bar_set_message(index, std::move(msg));
		owner->flip({});
	}

	void shader_loading_dialog_native::inc_value(u32 index, u32 value)
	{
		if (index < 2) g_shader_loading_progress.value[index] += value;
		dlg->progress_bar_increment(index, static_cast<f32>(value));
		owner->flip({});
	}

	void shader_loading_dialog_native::set_value(u32 index, u32 value)
	{
		if (index < 2) g_shader_loading_progress.value[index] = value;
		dlg->progress_bar_set_value(index, static_cast<f32>(value));
		owner->flip({});
	}

	void shader_loading_dialog_native::set_limit(u32 index, u32 limit)
	{
		if (index < 2) g_shader_loading_progress.limit[index] = limit;
		dlg->progress_bar_set_limit(index, limit);
		owner->flip({});
	}

	void shader_loading_dialog_native::refresh()
	{
		dlg->refresh();
	}

	void shader_loading_dialog_native::close()
	{
		if (std::exchange(m_active, false))
		{
			g_shader_loading_progress.set_skip_flag(nullptr);
			g_shader_loading_progress.active--;
		}

		dlg->return_code = CELL_OK;
		dlg->close(false, false);
	}

	void shader_loading_dialog_native::enable_hold_to_skip()
	{
		g_shader_loading_progress.set_skip_flag(m_skip_requested);

		dlg->show_gauge_button(true, [skip_requested = m_skip_requested]()
		{
			rsx_log.notice("User requested to skip shader loading");
			*skip_requested = true;
		});

		owner->flip({});
	}
}
