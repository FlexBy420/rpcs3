#include "stdafx.h"
#include "bpm_input.h"

#include "Input/gui_pad_thread.h"
#include "Input/pad_thread.h"
#include "Emu/Io/PadHandler.h"
#include "Emu/Io/pad_config.h"
#include "Emu/system_config.h"

LOG_CHANNEL(gui_log, "GUI");

namespace bpm
{
	using namespace std::chrono_literals;

	// Delay before a held button starts repeating, and the repeat intervals (getting faster the longer it is held)
	static constexpr auto repeat_delay = 380ms;
	static constexpr auto repeat_interval_slow = 120ms;
	static constexpr auto repeat_interval_fast = 60ms;
	static constexpr u32 repeat_fast_after = 8;

	static bool is_repeatable(button btn)
	{
		switch (btn)
		{
		case button::up:
		case button::down:
		case button::left:
		case button::right:
		case button::l1:
		case button::r1:
		case button::l2:
		case button::r2:
			return true;
		default:
			return false;
		}
	}

	input::input(QObject* parent)
		: QObject(parent)
	{
	}

	input::~input()
	{
		stop();
	}

	void input::start(bool use_emu_pads)
	{
		if (m_thread)
		{
			if (m_use_emu_pads == use_emu_pads)
			{
				return;
			}

			stop();
		}

		m_use_emu_pads = use_emu_pads;

		m_thread = std::make_unique<named_thread<std::function<void()>>>("BPM Input Thread", [this]() { run(); });
	}

	void input::stop()
	{
		// Aborts and joins the thread
		m_thread.reset();
		m_handler.reset();
		m_pad.reset();

		for (auto& held : m_held)
		{
			held = false;
		}

		for (auto& axis : m_axes)
		{
			axis = 0;
		}
	}

	bool input::init()
	{
		m_handler.reset();
		m_pad.reset();
		m_states = {};

		g_cfg_input_configs.load();

		std::string active_config = g_cfg_input_configs.active_configs.get_value("");

		if (active_config.empty())
		{
			active_config = g_cfg_input_configs.active_configs.get_value(g_cfg_input_configs.global_key);
		}

		gui_log.notice("Big Picture Mode: Using input configuration: '%s'", active_config);

		// Load in order to get the pad handlers
		g_cfg_input.load("", active_config);

		// Adjust to the different pad handlers
		for (usz i = 0; i < g_cfg_input.player.size(); i++)
		{
			std::shared_ptr<PadHandlerBase> handler;
			gui_pad_thread::init_pad_config(g_cfg_input.player[i]->config, g_cfg_input.player[i]->handler, handler);
		}

		// Reload with proper defaults
		g_cfg_input.load("", active_config);

		for (u32 i = 0; i < g_cfg_input.player.size(); i++)
		{
			cfg_player* cfg = g_cfg_input.player[i];

			const pad_handler handler_type = cfg->handler.get();
			std::shared_ptr<PadHandlerBase> handler = gui_pad_thread::get_handler(handler_type);

			if (!handler)
			{
				continue;
			}

			cfg->config.lstick_anti_deadzone.set(0);
			cfg->config.rstick_anti_deadzone.set(0);

			handler->Init();

			m_handler = handler;
			m_pad = std::make_shared<Pad>(handler_type, i, CELL_PAD_STATUS_DISCONNECTED, CELL_PAD_CAPABILITY_PS3_CONFORMITY | CELL_PAD_CAPABILITY_PRESS_MODE | CELL_PAD_CAPABILITY_ACTUATOR, CELL_PAD_DEV_TYPE_STANDARD);

			if (!handler->bindPadToDevice(m_pad))
			{
				gui_log.error("Big Picture Mode: Failed to bind device '%s' to handler %s.", cfg->device.to_string(), handler_type);
			}

			gui_log.notice("Big Picture Mode: Using pad %d: device='%s', handler=%s", i, cfg->device.to_string(), handler_type);

			// We only use one pad
			break;
		}

		if (!m_handler || !m_pad)
		{
			gui_log.notice("Big Picture Mode: No controller configured. Only keyboard navigation is available.");
			return false;
		}

		return true;
	}

	void input::run()
	{
		if (m_use_emu_pads)
		{
			run_with_emu_pads();
			return;
		}

		if (!init())
		{
			return;
		}

		auto last_bind = std::chrono::steady_clock::now();

		while (thread_ctrl::state() != thread_state::aborting)
		{
			m_handler->process();

			if (thread_ctrl::state() == thread_state::aborting)
			{
				break;
			}

			process(m_pad.get());

			if (!m_connected)
			{
				if (const auto now = std::chrono::steady_clock::now(); now - last_bind >= std::chrono::seconds(3))
				{
					last_bind = now;

					if (!rebind())
					{
						return;
					}
				}
			}

			thread_ctrl::wait_for(8000);
		}
	}

	bool input::rebind()
	{
		const pad_handler handler_type = m_pad->m_pad_handler;
		const u32 player_id = m_pad->m_player_id;

		std::shared_ptr<PadHandlerBase> handler = gui_pad_thread::get_handler(handler_type);

		if (!handler)
		{
			return false;
		}

		handler->Init();

		auto pad = std::make_shared<Pad>(handler_type, player_id, CELL_PAD_STATUS_DISCONNECTED, CELL_PAD_CAPABILITY_PS3_CONFORMITY | CELL_PAD_CAPABILITY_PRESS_MODE | CELL_PAD_CAPABILITY_ACTUATOR, CELL_PAD_DEV_TYPE_STANDARD);

		if (!handler->bindPadToDevice(pad))
		{
			// Keep the old handler, it may still find the controller on its own
			return true;
		}

		handler->process();

		if (pad->is_connected())
		{
			gui_log.notice("Big Picture Mode: found controller '%s' of player %d", g_cfg_input.player[player_id]->device.to_string(), player_id + 1);
		}

		m_handler = std::move(handler);
		m_pad = std::move(pad);
		return true;
	}

	void input::run_with_emu_pads()
	{
		gui_log.notice("Big Picture Mode: Using the controllers of the running game");

		m_states = {};
		m_connected = false;

		while (thread_ctrl::state() != thread_state::aborting)
		{
			{
				std::lock_guard lock(pad::g_pad_mutex);

				const Pad* active = nullptr;

				if (pad_thread* handler = pad::get_pad_thread(true))
				{
					for (const auto& pad : handler->GetPads())
					{
						if (pad && !pad->is_fake_pad && pad->is_connected())
						{
							active = pad.get();
							break;
						}
					}
				}

				process(active);
			}

			thread_ctrl::wait_for(8000);
		}
	}

	void input::emit_button(button btn, bool is_repeat)
	{
		// Emit on the GUI thread. The functor is dropped if this object gets destroyed in the meantime.
		QMetaObject::invokeMethod(this, [this, btn, is_repeat]()
		{
			Q_EMIT button_pressed(btn, is_repeat);
		}, Qt::QueuedConnection);
	}

	void input::handle(button btn, bool pressed)
	{
		button_state& state = m_states[static_cast<usz>(btn)];
		const auto now = std::chrono::steady_clock::now();

		m_held[static_cast<usz>(btn)] = pressed && state.seen_released;

		if (!pressed)
		{
			state.pressed = false;
			state.seen_released = true;
			state.repeat_count = 0;
			return;
		}

		if (!state.seen_released)
		{
			// The button was held down before we started listening (e.g. the button that closed the game)
			return;
		}

		if (!state.pressed)
		{
			state.pressed = true;
			state.repeat_count = 0;
			state.next_repeat = now + repeat_delay;
			emit_button(btn, false);
			return;
		}

		if (is_repeatable(btn) && now >= state.next_repeat)
		{
			state.repeat_count++;
			state.next_repeat = now + (state.repeat_count >= repeat_fast_after ? repeat_interval_fast : repeat_interval_slow);
			emit_button(btn, true);
		}
	}

	QPointF input::stick(bool right) const
	{
		const usz base = right ? 2 : 0;
		return QPointF(std::clamp(m_axes[base].load() / 127.0, -1.0, 1.0), std::clamp(m_axes[base + 1].load() / 127.0, -1.0, 1.0));
	}

	void input::process(const Pad* pad)
	{
		const bool connected = pad && pad->is_connected();

		if (connected != m_connected)
		{
			m_connected = connected;

			QMetaObject::invokeMethod(this, [this, connected]()
			{
				Q_EMIT controller_changed(connected);
			}, Qt::QueuedConnection);

			if (!connected)
			{
				m_states = {};

				for (auto& held : m_held)
				{
					held = false;
				}

				for (auto& axis : m_axes)
				{
					axis = 0;
				}
			}
		}

		if (!connected)
		{
			return;
		}

		const bool circle_is_enter = g_cfg.sys.enter_button_assignment == enter_button_assign::circle;

		std::array<bool, button_count> pressed{};
		const auto press = [&pressed](button btn, bool is_pressed)
		{
			pressed[static_cast<usz>(btn)] |= is_pressed;
		};

		for (const Button& b : pad->m_buttons)
		{
			if (b.m_offset == special_button_offset)
			{
				// The extra menu buttons of Big Picture Mode
				switch (b.m_outKeyCode)
				{
				case special_button_value::bpm_menu: press(button::ps, b.m_pressed); break;
				case special_button_value::bpm_quick_menu: press(button::quick_menu, b.m_pressed); break;
				default: break;
				}
			}
			else if (b.m_offset == CELL_PAD_BTN_OFFSET_DIGITAL1)
			{
				switch (b.m_outKeyCode)
				{
				case CELL_PAD_CTRL_LEFT: press(button::left, b.m_pressed); break;
				case CELL_PAD_CTRL_RIGHT: press(button::right, b.m_pressed); break;
				case CELL_PAD_CTRL_UP: press(button::up, b.m_pressed); break;
				case CELL_PAD_CTRL_DOWN: press(button::down, b.m_pressed); break;
				case CELL_PAD_CTRL_L3: press(button::l3, b.m_pressed); break;
				case CELL_PAD_CTRL_R3: press(button::r3, b.m_pressed); break;
				case CELL_PAD_CTRL_SELECT: press(button::select, b.m_pressed); break;
				case CELL_PAD_CTRL_START: press(button::start, b.m_pressed); break;
				case CELL_PAD_CTRL_PS: press(button::ps, b.m_pressed); break;
				default: break;
				}
			}
			else if (b.m_offset == CELL_PAD_BTN_OFFSET_DIGITAL2)
			{
				switch (b.m_outKeyCode)
				{
				case CELL_PAD_CTRL_CROSS: press(circle_is_enter ? button::cancel : button::confirm, b.m_pressed); break;
				case CELL_PAD_CTRL_CIRCLE: press(circle_is_enter ? button::confirm : button::cancel, b.m_pressed); break;
				case CELL_PAD_CTRL_TRIANGLE: press(button::triangle, b.m_pressed); break;
				case CELL_PAD_CTRL_SQUARE: press(button::square, b.m_pressed); break;
				case CELL_PAD_CTRL_L1: press(button::l1, b.m_pressed); break;
				case CELL_PAD_CTRL_R1: press(button::r1, b.m_pressed); break;
				case CELL_PAD_CTRL_L2: press(button::l2, b.m_pressed); break;
				case CELL_PAD_CTRL_R2: press(button::r2, b.m_pressed); break;
				default: break;
				}
			}
		}

		for (const AnalogStick& stick : pad->m_sticks)
		{
			const auto stick_dir = [&](button negative, button positive)
			{
				const bool was_neg = m_states[static_cast<usz>(negative)].pressed;
				const bool was_pos = m_states[static_cast<usz>(positive)].pressed;
				const int value = stick.m_value;

				press(negative, value < (was_neg ? 80 : 40));
				press(positive, value > (was_pos ? 176 : 216));
			};

			switch (stick.m_offset)
			{
			case CELL_PAD_BTN_OFFSET_ANALOG_LEFT_X: stick_dir(button::left, button::right); m_axes[0] = stick.m_value - 128; break;
			case CELL_PAD_BTN_OFFSET_ANALOG_LEFT_Y: stick_dir(button::up, button::down); m_axes[1] = stick.m_value - 128; break;
			case CELL_PAD_BTN_OFFSET_ANALOG_RIGHT_X: m_axes[2] = stick.m_value - 128; break;
			case CELL_PAD_BTN_OFFSET_ANALOG_RIGHT_Y: m_axes[3] = stick.m_value - 128; break;
			default: break;
			}
		}

		for (usz i = 0; i < button_count; i++)
		{
			handle(static_cast<button>(i), pressed[i]);
		}
	}
}
