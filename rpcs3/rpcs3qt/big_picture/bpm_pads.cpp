#include "stdafx.h"
#include "bpm_pads.h"
#include "bpm_list_page.h"
#include "bpm_window.h"

#include "rpcs3qt/game_list_frame.h"
#include "Emu/Io/PadHandler.h"
#include "Emu/Io/pad_config.h"
#include "Input/keyboard_pad_handler.h"
#include "Input/pad_thread.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QPainter>

#include <chrono>

LOG_CHANNEL(gui_log, "GUI");

namespace bpm
{
	static QString tr_bpm(const char* text)
	{
		return QCoreApplication::translate("bpm", text);
	}

	static QString tr_pad(const char* text)
	{
		return QCoreApplication::translate("pad_settings_dialog", text);
	}

	static int wrap(int value, int count)
	{
		return count <= 0 ? 0 : ((value % count) + count) % count;
	}

	namespace
	{
		struct binding_desc
		{
			const char* group;
			const char* label;
			cfg::string cfg_pad::* entry;
		};

		const std::vector<binding_desc>& binding_table()
		{
			static const std::vector<binding_desc> table =
			{
				{ QT_TRANSLATE_NOOP("bpm", "Left Stick"), QT_TRANSLATE_NOOP("bpm", "Up"), &cfg_pad::ls_up },
				{ QT_TRANSLATE_NOOP("bpm", "Left Stick"), QT_TRANSLATE_NOOP("bpm", "Down"), &cfg_pad::ls_down },
				{ QT_TRANSLATE_NOOP("bpm", "Left Stick"), QT_TRANSLATE_NOOP("bpm", "Left"), &cfg_pad::ls_left },
				{ QT_TRANSLATE_NOOP("bpm", "Left Stick"), QT_TRANSLATE_NOOP("bpm", "Right"), &cfg_pad::ls_right },
				{ QT_TRANSLATE_NOOP("bpm", "D-Pad"), QT_TRANSLATE_NOOP("bpm", "Up"), &cfg_pad::up },
				{ QT_TRANSLATE_NOOP("bpm", "D-Pad"), QT_TRANSLATE_NOOP("bpm", "Down"), &cfg_pad::down },
				{ QT_TRANSLATE_NOOP("bpm", "D-Pad"), QT_TRANSLATE_NOOP("bpm", "Left"), &cfg_pad::left },
				{ QT_TRANSLATE_NOOP("bpm", "D-Pad"), QT_TRANSLATE_NOOP("bpm", "Right"), &cfg_pad::right },
				{ QT_TRANSLATE_NOOP("bpm", "Shoulder Buttons"), "L1", &cfg_pad::l1 },
				{ QT_TRANSLATE_NOOP("bpm", "Shoulder Buttons"), "L2", &cfg_pad::l2 },
				{ QT_TRANSLATE_NOOP("bpm", "Shoulder Buttons"), "L3", &cfg_pad::l3 },
				{ QT_TRANSLATE_NOOP("bpm", "Shoulder Buttons"), "R1", &cfg_pad::r1 },
				{ QT_TRANSLATE_NOOP("bpm", "Shoulder Buttons"), "R2", &cfg_pad::r2 },
				{ QT_TRANSLATE_NOOP("bpm", "Shoulder Buttons"), "R3", &cfg_pad::r3 },
				{ QT_TRANSLATE_NOOP("bpm", "Face Buttons"), QT_TRANSLATE_NOOP("bpm", "Triangle"), &cfg_pad::triangle },
				{ QT_TRANSLATE_NOOP("bpm", "Face Buttons"), QT_TRANSLATE_NOOP("bpm", "Circle"), &cfg_pad::circle },
				{ QT_TRANSLATE_NOOP("bpm", "Face Buttons"), QT_TRANSLATE_NOOP("bpm", "Cross"), &cfg_pad::cross },
				{ QT_TRANSLATE_NOOP("bpm", "Face Buttons"), QT_TRANSLATE_NOOP("bpm", "Square"), &cfg_pad::square },
				{ QT_TRANSLATE_NOOP("bpm", "System Buttons"), "Start", &cfg_pad::start },
				{ QT_TRANSLATE_NOOP("bpm", "System Buttons"), "Select", &cfg_pad::select },
				{ QT_TRANSLATE_NOOP("bpm", "System Buttons"), "PS", &cfg_pad::ps },
				{ QT_TRANSLATE_NOOP("bpm", "System Buttons"), QT_TRANSLATE_NOOP("bpm", "Big Picture Menu"), &cfg_pad::bpm_menu_button },
				{ QT_TRANSLATE_NOOP("bpm", "System Buttons"), QT_TRANSLATE_NOOP("bpm", "Big Picture Quick Menu"), &cfg_pad::bpm_quick_menu_button },
				{ QT_TRANSLATE_NOOP("bpm", "Right Stick"), QT_TRANSLATE_NOOP("bpm", "Up"), &cfg_pad::rs_up },
				{ QT_TRANSLATE_NOOP("bpm", "Right Stick"), QT_TRANSLATE_NOOP("bpm", "Down"), &cfg_pad::rs_down },
				{ QT_TRANSLATE_NOOP("bpm", "Right Stick"), QT_TRANSLATE_NOOP("bpm", "Left"), &cfg_pad::rs_left },
				{ QT_TRANSLATE_NOOP("bpm", "Right Stick"), QT_TRANSLATE_NOOP("bpm", "Right"), &cfg_pad::rs_right },
				{ QT_TRANSLATE_NOOP("bpm", "Special Buttons"), QT_TRANSLATE_NOOP("bpm", "Pressure Intensity"), &cfg_pad::pressure_intensity_button },
				{ QT_TRANSLATE_NOOP("bpm", "Special Buttons"), QT_TRANSLATE_NOOP("bpm", "Analog Limiter"), &cfg_pad::analog_limiter_button },
				{ QT_TRANSLATE_NOOP("bpm", "Special Buttons"), QT_TRANSLATE_NOOP("bpm", "Orientation Reset"), &cfg_pad::orientation_reset_button },
			};
			return table;
		}

		class pad_settings_page : public list_page
		{
		public:
			pad_settings_page(window& win, game_ptr game)
				: list_page(win, tr_pad("Gamepad Settings"), game ? game->title : tr_bpm("Global input configuration"), game)
				, m_game(std::move(game))
			{
				m_title_id = m_game ? m_game->info->serial : std::string();

				pad::set_enabled(false);

				g_cfg_input_configs.load();

				if (m_title_id.empty())
				{
					m_config_file = g_cfg_input_configs.active_configs.get_value(g_cfg_input_configs.global_key);
				}
				else
				{
					m_config_file = m_title_id;
				}

				if (m_config_file.empty())
				{
					m_config_file = g_cfg_input_configs.default_config;
				}

				if (!g_cfg_input.load(m_title_id, m_config_file, true))
				{
					gui_log.notice("Big Picture Mode: Loaded empty pad config");
				}

				for (usz i = 0; i < g_cfg_input.player.size(); i++)
				{
					std::shared_ptr<PadHandlerBase> handler;
					pad_thread::InitPadConfig(g_cfg_input.player[i]->config, g_cfg_input.player[i]->handler, handler);
				}

				if (!g_cfg_input.load(m_title_id, m_config_file, true))
				{
					gui_log.notice("Big Picture Mode: Reloaded empty pad config");
				}

				update_handler();

				set_builder([this]() { return build(); });

				add_button(button::square, tr_bpm("Clear"), [this]() { clear_selected(); });

				set_on_close([this]() { save(); });
			}

			~pad_settings_page() override
			{
				pad::set_enabled(true);
			}

			void on_button(button btn, bool is_repeat) override
			{
				if (m_capturing || std::chrono::steady_clock::now() < m_ignore_until)
				{
					if (m_capturing && btn == button::cancel && m_handler && m_handler->m_type == pad_handler::keyboard)
					{
						stop_capture();
					}
					return;
				}

				switch (btn)
				{
				case button::l1:
				case button::r1:
					if (!is_repeat)
					{
						m_player = static_cast<u32>(wrap(static_cast<int>(m_player) + (btn == button::r1 ? 1 : -1), static_cast<int>(g_cfg_input.player.size())));
						update_handler();
						rebuild();
						play_ui_sound(ui_sound::cursor);
					}
					return;
				default:
					break;
				}

				list_page::on_button(btn, is_repeat);
			}

			bool grabs_all_buttons() const override
			{
				return m_capturing || std::chrono::steady_clock::now() < m_ignore_until;
			}

			bool on_key(QKeyEvent* event) override
			{
				if (!m_capturing || !m_handler || m_handler->m_type != pad_handler::keyboard)
				{
					return false;
				}

				if (event->key() == Qt::Key_Escape)
				{
					stop_capture();
					return true;
				}

				const std::string key = keyboard_pad_handler::GetKeyName(event, false);

				if (!key.empty() && m_capture_entry)
				{
					m_capture_entry->from_string(key);
					play_ui_sound(ui_sound::accept);
				}

				stop_capture();
				return true;
			}

			std::vector<hint> hints() const override
			{
				if (m_capturing)
				{
					return {};
				}

				std::vector<hint> result = list_page::hints();
				result.insert(result.begin(), { button::l1, tr_bpm("Player") });
				return result;
			}

			void update(double dt) override
			{
				list_page::update(dt);

				if (m_capturing)
				{
					poll_capture();
				}
			}

			void paint(QPainter& p, const QSizeF& size) override
			{
				list_page::paint(p, size);

				// Player tabs
				p.save();
				p.setRenderHint(QPainter::Antialiasing, true);
				const QFont font = make_font(20, QFont::Bold, 1.0);
				p.setFont(font);

				qreal x = size.width() - metrics::margin;
				for (usz i = g_cfg_input.player.size(); i-- > 0;)
				{
					const QString text = tr_pad("Player %0").arg(i + 1);
					const qreal w = text_width(p, font, text) + 36;
					const QRectF rect(x - w, 120, w, 44);
					const QColor fg = draw_button_plate(p, rect, i == m_player ? 1.0 : 0.0, button_style::normal, 22);
					p.setPen(fg);
					p.setFont(font);
					p.drawText(rect, Qt::AlignCenter | Qt::TextDontClip, text);
					x -= w + 10;
				}

				// Waiting for a button
				if (m_capturing)
				{
					p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, 170));
					const QRectF box((size.width() - 760) / 2, size.height() / 2 - 120, 760, 240);
					draw_panel(p, box, 18, 250);

					const int seconds = std::max(0, static_cast<int>(std::ceil(m_capture_left)));
					p.setPen(colors::text);
					p.setFont(make_font(32, QFont::Bold));
					p.drawText(box.adjusted(30, 30, -30, -130), Qt::AlignCenter, m_capture_label);
					p.setFont(make_font(22));
					p.setPen(colors::text_dim);
					p.drawText(box.adjusted(30, 110, -30, -30), Qt::AlignCenter | Qt::TextWordWrap,
						(m_handler && m_handler->m_type == pad_handler::keyboard
							? tr_bpm("Press a key (Esc to cancel)")
							: tr_bpm("Press a button or move a stick")) + QStringLiteral("\n") + tr_pad("[ Waiting %1 ]").arg(seconds));
				}

				p.restore();
			}

		private:
			cfg_player& player() const { return *g_cfg_input.player[m_player]; }

			void update_handler()
			{
				m_handler = pad_thread::GetHandler(player().handler);

				if (m_handler)
				{
					pad_thread::InitPadConfig(player().config, player().handler, m_handler);
					m_handler->Init();
				}

				m_devices.clear();

				if (!m_handler)
				{
					return;
				}

				switch (m_handler->m_type)
				{
				case pad_handler::null:
					break;
#ifdef _WIN32
				case pad_handler::xinput:
				case pad_handler::mm:
#endif
				case pad_handler::ds3:
				case pad_handler::ds4:
				case pad_handler::dualsense:
				case pad_handler::skateboard:
				case pad_handler::move:
#ifdef HAVE_OPENXR
				case pad_handler::openxr:
#endif
					for (usz i = 1; i <= m_handler->max_devices(); i++)
					{
						m_devices.push_back(m_handler->name_string() + std::to_string(i));
					}
					break;
				default:
					for (const pad_list_entry& entry : m_handler->list_devices())
					{
						if (!entry.is_buddy_only)
						{
							m_devices.push_back(entry.name);
						}
					}
					break;
				}
			}

			void change_handler(int dir)
			{
				const std::vector<std::string> handlers = player().handler.to_list();
				const std::string current = player().handler.to_string();
				int index = 0;

				for (usz i = 0; i < handlers.size(); i++)
				{
					if (handlers[i] == current) index = static_cast<int>(i);
				}

				const std::string next = handlers[wrap(index + dir, static_cast<int>(handlers.size()))];

				player().backup_config(m_devices.empty() ? std::string{} : m_devices.front());

				if (!player().handler.from_string(next))
				{
					gui_log.error("Big Picture Mode: Failed to set pad handler %s", next);
					return;
				}

				m_handler = pad_thread::GetHandler(player().handler);
				pad_thread::InitPadConfig(player().config, player().handler, m_handler);
				player().restore_config(player().handler.get());

				update_handler();

				if (!m_devices.empty() && std::find(m_devices.cbegin(), m_devices.cend(), player().device.to_string()) == m_devices.cend())
				{
					player().device.from_string(m_devices.front());
				}

				rebuild();
			}

			std::vector<list_item> build()
			{
				std::vector<list_item> items;
				m_item_entries.clear();

				items.push_back({ .label = tr_pad("Player %0").arg(m_player + 1), .is_header = true });

				{
					list_item item;
					item.label = tr_pad("Handlers");
					item.value = [this]() { return QString::fromStdString(player().handler.to_string()); };
					item.change = [this](int dir) { change_handler(dir); };
					items.push_back(std::move(item));
				}

				{
					list_item item;
					item.label = tr_pad("Devices");
					item.enabled = [this]() { return !m_devices.empty(); };
					item.value = [this]()
					{
						const std::string device = player().device.to_string();
						return device.empty() ? tr_bpm("No Device Detected") : QString::fromStdString(device);
					};
					item.change = [this](int dir)
					{
						update_handler();

						if (m_devices.empty()) return;

						const auto it = std::find(m_devices.cbegin(), m_devices.cend(), player().device.to_string());
						const int index = it == m_devices.cend() ? 0 : static_cast<int>(std::distance(m_devices.cbegin(), it));
						player().device.from_string(m_devices[wrap(index + dir, static_cast<int>(m_devices.size()))]);
					};
					items.push_back(std::move(item));
				}

				if (!m_handler || m_handler->m_type == pad_handler::null)
				{
					return items;
				}

				QString group;

				for (const binding_desc& desc : binding_table())
				{
					if (desc.entry == &cfg_pad::pressure_intensity_button && !m_handler->has_pressure_intensity_button()) continue;
					if (desc.entry == &cfg_pad::analog_limiter_button && !m_handler->has_analog_limiter_button()) continue;
					if (desc.entry == &cfg_pad::orientation_reset_button && !m_handler->has_orientation()) continue;

					if (tr_bpm(desc.group) != group)
					{
						group = tr_bpm(desc.group);
						items.push_back({ .label = group, .is_header = true });
					}

					cfg::string* entry = &(player().config.*desc.entry);
					const QString label = tr_bpm(desc.label);

					list_item item;
					item.label = label;
					item.description = tr_bpm("Select to bind a new button. Square clears the binding.");
					item.value = [entry]()
					{
						const QString text = QString::fromStdString(entry->to_string());
						return text.isEmpty() ? tr_bpm("-") : QString(text).replace(",", ", ").replace("&", " + ");
					};
					item.activate = [this, entry, text = group + QStringLiteral(": ") + label]()
					{
						start_capture(entry, text);
					};
					m_item_entries.resize(items.size());
					m_item_entries.push_back(entry);
					items.push_back(std::move(item));
				}

				items.push_back({ .label = tr_bpm("Configuration"), .is_header = true });

				list_item reset;
				reset.label = tr_bpm("Restore defaults");
				reset.description = tr_bpm("Resets all bindings of this player to the defaults of the handler.");
				reset.is_danger = true;
				reset.activate = [this]()
				{
					m_window.ask(tr_bpm("Restore Defaults"), tr_bpm("Reset all bindings of player %0?").arg(m_player + 1), tr_bpm("Reset"), [this]()
					{
						player().config.from_default();
						pad_thread::InitPadConfig(player().config, player().handler, m_handler);
					}, true);
				};
				items.push_back(std::move(reset));

				return items;
			}

			void clear_selected()
			{
				if (selected() < m_item_entries.size() && m_item_entries[selected()])
				{
					m_item_entries[selected()]->from_string("");
					play_ui_sound(ui_sound::cancel);
					rebuild();
				}
			}

			void start_capture(cfg::string* entry, const QString& label)
			{
				m_capturing = true;
				m_capture_entry = entry;
				m_capture_label = label;
				m_capture_left = 5.0;
				m_capture_first = true;
				m_capture_pressed.clear();
				m_capture_timer_started = false;
				m_last_poll = std::chrono::steady_clock::now();
			}

			void stop_capture()
			{
				m_capturing = false;
				m_capture_entry = nullptr;
				m_ignore_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(450);
				rebuild();
			}

			void poll_capture()
			{
				const auto now = std::chrono::steady_clock::now();
				m_capture_left -= std::chrono::duration<double>(now - m_last_poll).count();
				m_last_poll = now;

				if (m_capture_left <= 0.0)
				{
					play_ui_sound(ui_sound::cancel);
					stop_capture();
					return;
				}

				if (!m_handler || m_handler->m_type == pad_handler::keyboard)
				{
					return;
				}

				const std::vector<std::string> buttons =
				{
					player().config.l2.to_string(), player().config.r2.to_string(),
					player().config.ls_left.to_string(), player().config.ls_right.to_string(), player().config.ls_down.to_string(), player().config.ls_up.to_string(),
					player().config.rs_left.to_string(), player().config.rs_right.to_string(), player().config.rs_down.to_string(), player().config.rs_up.to_string(),
				};

				const auto call_type = std::exchange(m_capture_first, false) ? PadHandlerBase::gui_call_type::reset_input : PadHandlerBase::gui_call_type::normal;

				m_handler->get_next_button_press(player().device.to_string(),
					[this](std::map<std::string, u16>&& pressed_buttons, std::array<std::pair<std::string, u16>, 2>&& pressed_sticks, std::string, u32, pad_preview_values&&, pad_capabilities&&)
					{
						for (const auto& [key, value] : pressed_buttons)
						{
							if (value) m_capture_pressed[key] = std::max(m_capture_pressed[key], value);
						}

						for (const auto& [key, value] : pressed_sticks)
						{
							if (value && !key.empty()) m_capture_pressed[key] = std::max(m_capture_pressed[key], value);
						}
					}, nullptr, call_type, buttons);

				if (m_capture_pressed.empty())
				{
					return;
				}

				if (!m_capture_timer_started)
				{
					m_capture_timer_started = true;
					m_capture_first_press = now;
					return;
				}

				if (now - m_capture_first_press < std::chrono::milliseconds(100))
				{
					return;
				}

				std::string binding;
				for (const auto& [key, value] : m_capture_pressed)
				{
					if (!binding.empty()) binding += "&";
					binding += key;
				}

				if (m_capture_entry)
				{
					m_capture_entry->from_string(binding);
				}

				play_ui_sound(ui_sound::accept);
				stop_capture();
			}

			void save()
			{
				const std::string key = m_title_id.empty() ? g_cfg_input_configs.global_key : m_title_id;

				g_cfg_input_configs.active_configs.set_value(key, m_config_file);
				g_cfg_input_configs.save();
				g_cfg_input.save(m_title_id, m_config_file);

				gui_log.notice("Big Picture Mode: saved pad config '%s' (title='%s')", m_config_file, m_title_id);

				if (m_game && !m_game->info->has_custom_pad_config)
				{
					m_game->info->has_custom_pad_config = true;
					m_window.game_list()->ShowCustomConfigIcon(m_game->info);
				}

				m_window.restart_input();
			}

			game_ptr m_game;
			std::string m_title_id;
			std::string m_config_file;
			u32 m_player = 0;
			std::shared_ptr<PadHandlerBase> m_handler;
			std::vector<std::string> m_devices;
			std::vector<cfg::string*> m_item_entries;

			bool m_capturing = false;
			cfg::string* m_capture_entry = nullptr;
			QString m_capture_label;
			double m_capture_left = 0.0;
			bool m_capture_first = true;
			bool m_capture_timer_started = false;
			std::map<std::string, u16> m_capture_pressed;
			std::chrono::steady_clock::time_point m_capture_first_press{};
			std::chrono::steady_clock::time_point m_last_poll{};
			std::chrono::steady_clock::time_point m_ignore_until{};
		};
	}

	std::unique_ptr<page> make_pad_settings_page(window& win, const game_ptr& game)
	{
		return std::make_unique<pad_settings_page>(win, game);
	}
}
