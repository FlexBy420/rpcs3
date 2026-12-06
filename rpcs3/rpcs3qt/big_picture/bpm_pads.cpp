#include "stdafx.h"
#include "bpm_pads.h"
#include "bpm_list_page.h"
#include "bpm_window.h"

#include "rpcs3qt/game_list_frame.h"
#include "rpcs3qt/tooltips.h"
#include "Emu/Io/PadHandler.h"
#include "Emu/Io/pad_config.h"
#include "Input/keyboard_pad_handler.h"
#include "Input/pad_thread.h"
#include "Input/product_info.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>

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
				{ QT_TRANSLATE_NOOP("bpm", "Skateboard"), QT_TRANSLATE_NOOP("bpm", "IR Nose"), &cfg_pad::ir_nose },
				{ QT_TRANSLATE_NOOP("bpm", "Skateboard"), QT_TRANSLATE_NOOP("bpm", "IR Tail"), &cfg_pad::ir_tail },
				{ QT_TRANSLATE_NOOP("bpm", "Skateboard"), QT_TRANSLATE_NOOP("bpm", "IR Left"), &cfg_pad::ir_left },
				{ QT_TRANSLATE_NOOP("bpm", "Skateboard"), QT_TRANSLATE_NOOP("bpm", "IR Right"), &cfg_pad::ir_right },
				{ QT_TRANSLATE_NOOP("bpm", "Skateboard"), QT_TRANSLATE_NOOP("bpm", "Tilt Left"), &cfg_pad::tilt_left },
				{ QT_TRANSLATE_NOOP("bpm", "Skateboard"), QT_TRANSLATE_NOOP("bpm", "Tilt Right"), &cfg_pad::tilt_right },
			};
			return table;
		}

		static bool is_skateboard_binding(cfg::string cfg_pad::* entry)
		{
			return entry == &cfg_pad::ir_nose || entry == &cfg_pad::ir_tail || entry == &cfg_pad::ir_left ||
				entry == &cfg_pad::ir_right || entry == &cfg_pad::tilt_left || entry == &cfg_pad::tilt_right;
		}

		struct device_class_desc
		{
			u32 id;
			const char* name;
		};

		const std::vector<device_class_desc>& device_class_table()
		{
			static const std::vector<device_class_desc> table =
			{
				{ CELL_PAD_PCLASS_TYPE_STANDARD, QT_TRANSLATE_NOOP("pad_settings_dialog", "Standard (Pad)") },
				{ CELL_PAD_PCLASS_TYPE_GUITAR, QT_TRANSLATE_NOOP("pad_settings_dialog", "Guitar") },
				{ CELL_PAD_PCLASS_TYPE_DRUM, QT_TRANSLATE_NOOP("pad_settings_dialog", "Drum") },
				{ CELL_PAD_PCLASS_TYPE_DJ, QT_TRANSLATE_NOOP("pad_settings_dialog", "DJ") },
				{ CELL_PAD_PCLASS_TYPE_DANCEMAT, QT_TRANSLATE_NOOP("pad_settings_dialog", "Dance Mat") },
				{ CELL_PAD_PCLASS_TYPE_NAVIGATION, QT_TRANSLATE_NOOP("pad_settings_dialog", "PS Move Navigation") },
				{ CELL_PAD_PCLASS_TYPE_SKATEBOARD, QT_TRANSLATE_NOOP("pad_settings_dialog", "Skateboard") },
				{ CELL_PAD_FAKE_TYPE_GUNCON3, QT_TRANSLATE_NOOP("pad_settings_dialog", "GunCon 3") },
				{ CELL_PAD_FAKE_TYPE_TOP_SHOT_ELITE, QT_TRANSLATE_NOOP("pad_settings_dialog", "Top Shot Elite") },
				{ CELL_PAD_FAKE_TYPE_TOP_SHOT_FEARMASTER, QT_TRANSLATE_NOOP("pad_settings_dialog", "Top Shot Fearmaster") },
				{ CELL_PAD_FAKE_TYPE_GAMETABLET, QT_TRANSLATE_NOOP("pad_settings_dialog", "uDraw GameTablet") },
				{ CELL_PAD_FAKE_TYPE_COPILOT_1, QT_TRANSLATE_NOOP("pad_settings_dialog", "Copilot for Player 1") },
				{ CELL_PAD_FAKE_TYPE_COPILOT_2, QT_TRANSLATE_NOOP("pad_settings_dialog", "Copilot for Player 2") },
				{ CELL_PAD_FAKE_TYPE_COPILOT_3, QT_TRANSLATE_NOOP("pad_settings_dialog", "Copilot for Player 3") },
				{ CELL_PAD_FAKE_TYPE_COPILOT_4, QT_TRANSLATE_NOOP("pad_settings_dialog", "Copilot for Player 4") },
				{ CELL_PAD_FAKE_TYPE_COPILOT_5, QT_TRANSLATE_NOOP("pad_settings_dialog", "Copilot for Player 5") },
				{ CELL_PAD_FAKE_TYPE_COPILOT_6, QT_TRANSLATE_NOOP("pad_settings_dialog", "Copilot for Player 6") },
				{ CELL_PAD_FAKE_TYPE_COPILOT_7, QT_TRANSLATE_NOOP("pad_settings_dialog", "Copilot for Player 7") },
			};
			return table;
		}

		static QString product_name(::input::product_type type)
		{
			const auto tr = [](const char* text, const char* disambiguation)
			{
				return QCoreApplication::translate("pad_settings_dialog", text, disambiguation);
			};

			switch (type)
			{
			case ::input::product_type::playstation_3_controller: return tr("PS3 Controller", "PlayStation 3 Controller");
			case ::input::product_type::dance_dance_revolution_mat: return tr("Dance Dance Revolution", "Dance Dance Revolution Mat");
			case ::input::product_type::dj_hero_turntable: return tr("DJ Hero Turntable", "DJ Hero Turntable");
			case ::input::product_type::harmonix_rockband_drum_kit: return tr("Rock Band", "Harmonix Rock Band Drum Kit");
			case ::input::product_type::harmonix_rockband_drum_kit_2: return tr("Rock Band Pro", "Harmonix Rock Band Pro-Drum Kit");
			case ::input::product_type::harmonix_rockband_guitar: return tr("Rock Band", "Harmonix Rock Band Guitar");
			case ::input::product_type::red_octane_gh_drum_kit: return tr("Guitar Hero", "RedOctane Guitar Hero Drum Kit");
			case ::input::product_type::red_octane_gh_guitar: return tr("Guitar Hero", "RedOctane Guitar Hero Guitar");
			case ::input::product_type::rock_revolution_drum_kit: return tr("Rock Revolution", "Rock Revolution Drum Controller");
			case ::input::product_type::ps_move_navigation: return tr("PS Move Navigation", "PS Move Navigation Controller");
			case ::input::product_type::ride_skateboard: return tr("RIDE Skateboard", "Tony Hawk RIDE Skateboard Controller");
			case ::input::product_type::guncon_3: return tr("GunCon 3", "GunCon 3 Controller");
			case ::input::product_type::top_shot_elite: return tr("Top Shot Elite", "Top Shot Elite Controller");
			case ::input::product_type::top_shot_fearmaster: return tr("Top Shot Fearmaster", "Top Shot Fearmaster Controller");
			case ::input::product_type::udraw_gametablet: return tr("uDraw GameTablet", "uDraw GameTablet Controller");
			}

			return {};
		}

		// The Qt tooltips use HTML line breaks
		static QString plain_tooltip(const QString& text)
		{
			return QString(text).replace(QStringLiteral("<br>"), QStringLiteral("\n"));
		}

		class pad_settings_page : public list_page
		{
		public:
			pad_settings_page(window& win, game_ptr game)
				: list_page(win, tr_text::in_context("pad_settings_dialog", QT_TRANSLATE_NOOP("pad_settings_dialog", "Gamepad Settings")), game ? tr_text(game->title) : tr_text(QT_TRANSLATE_NOOP("bpm", "Global input configuration")), game)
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
				set_right_reserve(controller_width);

				add_button(button::square, QT_TRANSLATE_NOOP("bpm", "Clear"), [this]() { clear_selected(); });
				add_button(button::triangle, QT_TRANSLATE_NOOP("bpm", "Test Bindings"), [this]() { start_test(); });

				set_on_close([this]() { save(); });
			}

			~pad_settings_page() override
			{
				pad::set_enabled(true);
			}

			void on_button(button btn, bool is_repeat) override
			{
				if (m_testing)
				{
					return;
				}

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
				return m_testing || m_capturing || std::chrono::steady_clock::now() < m_ignore_until;
			}

			bool on_key(QKeyEvent* event) override
			{
				if (m_testing)
				{
					if (event->key() == Qt::Key_Escape || event->key() == Qt::Key_Backspace)
					{
						stop_test();
					}

					return true;
				}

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
				if (m_capturing || m_testing)
				{
					return {};
				}

				std::vector<hint> result = list_page::hints();
				result.insert(result.begin(), { button::l1, QCoreApplication::translate("bpm", "Player") });
				return result;
			}

			void update(double dt) override
			{
				list_page::update(dt);

				if (m_capturing)
				{
					poll_capture();
				}
				else if (m_testing)
				{
					poll_preview();
					poll_motion();

					const bool held = std::any_of(m_live_buttons.cbegin(), m_live_buttons.cend(), [](const auto& entry) { return entry.second > 0; });
					m_exit_hold = held ? m_exit_hold + dt : 0.0;

					if (m_exit_hold >= exit_hold_time)
					{
						stop_test();
					}
				}
			}

			void paint(QPainter& p, const QSizeF& size) override
			{
				list_page::paint(p, size);
				if (m_testing)
				{
					p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, 200));
					paint_controller(p, QRectF((size.width() - controller_width * 1.3) / 2, 190, controller_width * 1.3, size.height() - metrics::bottom_bar_height - 370));
					paint_test_footer(p, size);
				}
				else
				{
					paint_controller(p, QRectF(size.width() - metrics::margin - controller_width + 40, 190, controller_width - 40, size.height() - metrics::bottom_bar_height - 210));
				}

				p.save();
				p.setRenderHint(QPainter::Antialiasing, true);

				if (!m_testing)
				{
					const QFont font = make_font(20, QFont::Bold, 1.0);
					const QString text = tr_pad("Player %0").arg(m_player + 1).toUpper() + QStringLiteral("  /  %0").arg(g_cfg_input.player.size());
					const qreal glyph = 32.0;
					const qreal l1_w = button_glyph_width(button::l1, glyph);
					const qreal r1_w = button_glyph_width(button::r1, glyph);
					const qreal pill_w = text_width(p, font, text) + 48;
					const qreal total = l1_w + 16 + pill_w + 16 + r1_w;
					const qreal panel_left = size.width() - metrics::margin - controller_width + 40;
					const qreal x = panel_left + (controller_width - 40 - total) / 2;
					const QRectF pill(x + l1_w + 16, 110, pill_w, 44);

					draw_button_glyph(p, button::l1, QPointF(x + l1_w / 2, pill.center().y()), glyph);
					const QColor fg = draw_button_plate(p, pill, 1.0, button_style::normal, 22);
					p.setPen(fg);
					p.setFont(font);
					p.drawText(pill, Qt::AlignCenter | Qt::TextDontClip, text);
					draw_button_glyph(p, button::r1, QPointF(pill.right() + 16 + r1_w / 2, pill.center().y()), glyph);
				}
				else
				{
					p.setFont(make_font(22, QFont::DemiBold, 1.0));
					p.setPen(colors::text_dim);
					p.drawText(QRectF(0, 126, size.width(), 32), Qt::AlignCenter, tr_pad("Player %0").arg(m_player + 1).toUpper());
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
							? QCoreApplication::translate("bpm", "Press a key (Esc to cancel)")
							: QCoreApplication::translate("bpm", "Press a button or move a stick")) + QStringLiteral("\n") + tr_pad("[ Waiting %1 ]").arg(seconds));
				}

				p.restore();
			}

		private:
			static constexpr qreal controller_width = 820.0;

			cfg_player& player() const { return *g_cfg_input.player[m_player]; }

			static constexpr double exit_hold_time = 5.0;

			void start_test()
			{
				if (!has_preview())
				{
					play_ui_sound(ui_sound::error);
					m_window.show_message(QCoreApplication::translate("bpm", "Test Bindings"), QCoreApplication::translate("bpm", "The live preview isn't available for this handler."), true);
					return;
				}

				m_testing = true;
				m_live_first = true;
				m_live_buttons.clear();
				m_live_values = {};
				m_motion_values = { DEFAULT_MOTION_X, DEFAULT_MOTION_Y, DEFAULT_MOTION_Z, DEFAULT_MOTION_G };
				m_motion_live = false;
				m_exit_hold = 0.0;
			}

			void stop_test()
			{
				m_testing = false;
				m_exit_hold = 0.0;
				m_live_buttons.clear();
				m_live_values = {};
				m_ignore_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(600);
				play_ui_sound(ui_sound::cancel);
			}

			void paint_test_footer(QPainter& p, const QSizeF& size)
			{
				p.save();
				p.setRenderHint(QPainter::Antialiasing, true);

				p.setPen(colors::text);
				p.setFont(make_font(40, QFont::Bold));
				p.drawText(QRectF(0, 70, size.width(), 56), Qt::AlignCenter, QCoreApplication::translate("bpm", "Test Bindings"));

				const qreal bottom = size.height() - metrics::bottom_bar_height;
				p.setFont(make_font(22, QFont::DemiBold));
				p.setPen(colors::text_dim);
				p.drawText(QRectF(0, bottom - 130, size.width(), 34), Qt::AlignCenter, QCoreApplication::translate("bpm", "Hold any button to exit"));

				const qreal bar_w = 420.0;
				const QRectF bar((size.width() - bar_w) / 2, bottom - 84, bar_w, 10);
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(255, 255, 255, 40));
				p.drawRoundedRect(bar, 5, 5);
				p.setBrush(colors::blueberry);
				p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * std::clamp(m_exit_hold / exit_hold_time, 0.0, 1.0), bar.height()), 5, 5);
				p.restore();
			}

			bool has_preview() const
			{
				return m_handler && m_handler->m_type != pad_handler::null && m_handler->m_type != pad_handler::keyboard;
			}

			void poll_preview()
			{
				if (!has_preview() || std::chrono::steady_clock::now() < m_ignore_until)
				{
					m_live_connected = false;
					return;
				}

				const std::vector<std::string> buttons =
				{
					player().config.l2.to_string(), player().config.r2.to_string(),
					player().config.ls_left.to_string(), player().config.ls_right.to_string(), player().config.ls_down.to_string(), player().config.ls_up.to_string(),
					player().config.rs_left.to_string(), player().config.rs_right.to_string(), player().config.rs_down.to_string(), player().config.rs_up.to_string(),
				};

				const auto call_type = std::exchange(m_live_first, false) ? PadHandlerBase::gui_call_type::reset_input : PadHandlerBase::gui_call_type::normal;

				const auto callback = [this](std::map<std::string, u16>&& pressed_buttons, std::array<std::pair<std::string, u16>, 2>&& pressed_sticks, std::string, u32, pad_preview_values&& values, pad_capabilities&&)
				{
					m_live_buttons = std::move(pressed_buttons);

					for (const auto& [key, value] : pressed_sticks)
					{
						if (!key.empty() && value) m_live_buttons[key] = value;
					}

					m_live_values = values;
				};

				int reads = 1;

				switch (m_handler->m_type)
				{
				case pad_handler::ds3:
				case pad_handler::ds4:
				case pad_handler::dualsense:
				case pad_handler::skateboard:
				case pad_handler::move:
					reads = call_type == PadHandlerBase::gui_call_type::reset_input ? 1 : 32;
					break;
				default:
					break;
				}

				PadHandlerBase::connection status = PadHandlerBase::connection::disconnected;

				for (int i = 0; i < reads; i++)
				{
					status = m_handler->get_next_button_press(player().device.to_string(), callback, nullptr, call_type, buttons);

					if (status == PadHandlerBase::connection::disconnected)
					{
						break;
					}
				}

				m_live_connected = status != PadHandlerBase::connection::disconnected;

				if (!m_live_connected)
				{
					m_live_buttons.clear();
					m_live_values = {};
				}
			}

			qreal pressed(const cfg::string& entry) const
			{
				u16 best = 0;

				for (const pad::combo& combo : cfg_pad::get_combos(entry.to_string()))
				{
					u16 value = umax;

					for (const std::string& key : combo.buttons())
					{
						const auto it = m_live_buttons.find(key);
						value = std::min<u16>(value, it == m_live_buttons.cend() ? 0 : it->second);
					}

					if (!combo.buttons().empty())
					{
						best = std::max(best, value);
					}
				}

				return std::clamp(best / 255.0, 0.0, 1.0);
			}

			bool selected_is(std::initializer_list<cfg::string cfg_pad::*> entries) const
			{
				const usz index = selected();

				if (index >= m_item_entries.size() || !m_item_entries[index])
				{
					return false;
				}

				for (cfg::string cfg_pad::* entry : entries)
				{
					if (m_item_entries[index] == &(player().config.*entry))
					{
						return true;
					}
				}

				return false;
			}

			void paint_controller(QPainter& p, const QRectF& area)
			{
				const qreal svg_w = 400.0;
				const qreal svg_h = 250.0;
				const qreal scale = std::min((area.width() - 40) / svg_w, (area.height() - 220) / svg_h);

				if (scale <= 0.1)
				{
					return;
				}

				const QSizeF draw_size(svg_w * scale, svg_h * scale);
				const QPointF origin(area.center().x() - draw_size.width() / 2, area.top() + 110);
				const auto map = [&](qreal x, qreal y) { return QPointF(origin.x() + x * scale, origin.y() + y * scale); };
				const auto map_rect = [&](const QRectF& r) { return QRectF(map(r.left(), r.top()), QSizeF(r.width() * scale, r.height() * scale)); };

				p.save();
				p.setRenderHint(QPainter::Antialiasing, true);
				p.setRenderHint(QPainter::SmoothPixmapTransform, true);

				const QSize cache_size = (draw_size * 2).toSize();

				if (m_svg_cache.size() != cache_size)
				{
					QSvgRenderer renderer(QStringLiteral(":/Icons/DualShock_3.svg"));
					m_svg_cache = QImage(cache_size, QImage::Format_ARGB32_Premultiplied);
					m_svg_cache.fill(Qt::transparent);
					{
						QPainter ip(&m_svg_cache);
						ip.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
						renderer.render(&ip, QRectF(QPointF(0, 0), QSizeF(cache_size)));
						ip.setCompositionMode(QPainter::CompositionMode_SourceIn);
						ip.fillRect(m_svg_cache.rect(), QColor(205, 212, 230));
					}

					m_svg_bounds.clear();

					for (const char* id : { "LeftShoulder", "RightShoulder", "StartButton", "DpadButtonTop", "DpadButtonBottom", "DpadButtonLeft", "DpadButtonRight" })
					{
						m_svg_bounds[id] = renderer.boundsOnElement(QString::fromLatin1(id));
					}
				}

				const QColor active = colors::blueberry;
				const QColor focus_ring = colors::focus;
				const bool live = m_testing && m_live_connected && has_preview();

				const auto fill_value = [&](qreal value)
				{
					QColor c = active;
					c.setAlphaF(static_cast<float>(value > 0.0 ? 0.35 + 0.65 * value : 0.0));
					return c;
				};

				const auto ring = [&](const QPainterPath& path)
				{
					p.setPen(QPen(focus_ring, 3.0));
					p.setBrush(Qt::NoBrush);
					p.drawPath(path);
				};

				const auto circle_part = [&](qreal cx, qreal cy, qreal r, cfg::string cfg_pad::* entry)
				{
					const qreal value = live ? pressed(player().config.*entry) : 0.0;
					const QPointF c = map(cx, cy);

					if (value > 0.0)
					{
						const qreal radius = r * scale * (0.55 + 0.45 * value);
						p.setPen(Qt::NoPen);
						p.setBrush(fill_value(value));
						p.drawEllipse(c, radius, radius);
					}

					if (!m_testing && selected_is({ entry }))
					{
						QPainterPath path;
						path.addEllipse(c, r * scale + 5, r * scale + 5);
						ring(path);
					}
				};

				const auto rect_part = [&](const QRectF& svg_rect, std::initializer_list<cfg::string cfg_pad::*> entries, qreal radius)
				{
					qreal value = 0.0;

					if (live)
					{
						for (cfg::string cfg_pad::* entry : entries)
						{
							value = std::max(value, pressed(player().config.*entry));
						}
					}

					const QRectF r = map_rect(svg_rect);

					if (value > 0.0)
					{
						p.setPen(Qt::NoPen);
						p.setBrush(fill_value(value));
						p.drawRoundedRect(r, radius, radius);
					}

					if (!m_testing && selected_is(entries))
					{
						QPainterPath path;
						path.addRoundedRect(r.adjusted(-5, -5, 5, 5), radius + 4, radius + 4);
						ring(path);
					}
				};

				const auto trigger = [&](qreal x, cfg::string cfg_pad::* entry, int preview_index, const QString& label)
				{
					const QRectF bar = map_rect(QRectF(x, -46, 48, 16));
					qreal value = live ? std::clamp(m_live_values[preview_index] / static_cast<qreal>(std::max<u32>(1, m_handler->trigger_max)), 0.0, 1.0) : 0.0;

					if (live && m_live_values[preview_index] <= 0)
					{
						value = pressed(player().config.*entry);
					}

					p.setPen(Qt::NoPen);
					p.setBrush(QColor(255, 255, 255, 35));
					p.drawRoundedRect(bar, bar.height() / 2, bar.height() / 2);

					if (value > 0.0)
					{
						p.setBrush(active);
						p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * value, bar.height()), bar.height() / 2, bar.height() / 2);
					}

					if (!m_testing && selected_is({ entry }))
					{
						QPainterPath path;
						path.addRoundedRect(bar.adjusted(-5, -5, 5, 5), bar.height() / 2 + 5, bar.height() / 2 + 5);
						ring(path);
					}

					p.setFont(make_font(18, QFont::Bold));
					p.setPen(colors::text_dim);
					p.drawText(QRectF(bar.center().x() - 100, bar.top() - 34, 200, 28), Qt::AlignCenter | Qt::TextDontClip, live ? QStringLiteral("%0  %1%").arg(label).arg(static_cast<int>(std::round(value * 100))) : label);
				};

				const auto stick = [&](qreal cx, qreal cy, int x_index, int y_index, cfg::string cfg_pad::* click, std::initializer_list<cfg::string cfg_pad::*> directions)
				{
					const qreal max = static_cast<qreal>(std::max<u32>(1, m_handler ? m_handler->thumb_max : 255));
					const qreal sx = live ? std::clamp(m_live_values[x_index] / max, -1.0, 1.0) : 0.0;
					const qreal sy = live ? std::clamp(-m_live_values[y_index] / max, -1.0, 1.0) : 0.0;
					const qreal click_value = live ? pressed(player().config.*click) : 0.0;
					const QPointF knob = map(cx + sx * 14.0, cy + sy * 14.0);
					const qreal radius = 21.0 * scale;

					p.setPen(QPen(QColor(205, 212, 230), 2.0));
					p.setBrush(click_value > 0.0 ? fill_value(click_value) : QColor(255, 255, 255, 30));
					p.drawEllipse(knob, radius, radius);

					if (!m_testing && (selected_is({ click }) || selected_is(directions)))
					{
						QPainterPath path;
						path.addEllipse(map(cx, cy), 39 * scale + 6, 39 * scale + 6);
						ring(path);
					}
				};

				const auto bounds = [&](const char* id) { const auto it = m_svg_bounds.find(id); return it == m_svg_bounds.cend() ? QRectF() : it->second; };

				trigger(60, &cfg_pad::l2, 0, QStringLiteral("L2"));
				trigger(292, &cfg_pad::r2, 1, QStringLiteral("R2"));
				rect_part(bounds("LeftShoulder").adjusted(-2, -6, 2, 6), { &cfg_pad::l1 }, 6);
				rect_part(bounds("RightShoulder").adjusted(-2, -6, 2, 6), { &cfg_pad::r1 }, 6);

				p.drawImage(QRectF(origin, draw_size), m_svg_cache);

				circle_part(318.5, 122.5, 13, &cfg_pad::cross);
				circle_part(347.5, 93.5, 13, &cfg_pad::circle);
				circle_part(289.5, 93.5, 13, &cfg_pad::square);
				circle_part(318.5, 64.5, 13, &cfg_pad::triangle);
				circle_part(201, 129, 13, &cfg_pad::ps);
				rect_part(QRectF(155, 95, 20, 10), { &cfg_pad::select }, 3);
				rect_part(bounds("StartButton"), { &cfg_pad::start }, 3);
				rect_part(bounds("DpadButtonTop"), { &cfg_pad::up }, 3);
				rect_part(bounds("DpadButtonBottom"), { &cfg_pad::down }, 3);
				rect_part(bounds("DpadButtonLeft"), { &cfg_pad::left }, 3);
				rect_part(bounds("DpadButtonRight"), { &cfg_pad::right }, 3);

				stick(143.4, 154, 2, 3, &cfg_pad::l3, { &cfg_pad::ls_up, &cfg_pad::ls_down, &cfg_pad::ls_left, &cfg_pad::ls_right });
				stick(258, 154, 4, 5, &cfg_pad::r3, { &cfg_pad::rs_up, &cfg_pad::rs_down, &cfg_pad::rs_left, &cfg_pad::rs_right });

				p.setFont(make_font(20, QFont::DemiBold));
				p.setPen(colors::text_dim);
				const QRectF status_rect(area.left(), origin.y() + draw_size.height() + 30, area.width(), 32);
				QString status;

				if (!m_handler || m_handler->m_type == pad_handler::null)
				{
					status = QCoreApplication::translate("bpm", "No handler selected");
				}
				else if (m_handler->m_type == pad_handler::keyboard)
				{
					status = QCoreApplication::translate("bpm", "Live preview isn't available for the keyboard");
				}
				else if (!m_testing)
				{
					status = QCoreApplication::translate("bpm", "Press Triangle to test the bindings");
				}
				else
				{
					status = m_live_connected ? QString::fromStdString(player().device.to_string()) : QCoreApplication::translate("bpm", "Controller not connected");
				}

				p.drawText(status_rect, Qt::AlignCenter, status);

				if (m_testing)
				{
					paint_sticks(p, QPointF(origin.x() - 70 - 300, origin.y() + 30));

					if (has_motion_preview())
					{
						paint_motion(p, QPointF(origin.x() + draw_size.width() + 70, origin.y() + 30));
					}
				}

				p.restore();
			}

			bool has_motion_preview() const
			{
				return has_preview() && m_handler->has_motion();
			}

			std::string motion_device() const
			{
#ifdef HAVE_LIBEVDEV
				// evdev reads the motion sensors from a separate device
				if (m_handler && m_handler->m_type == pad_handler::evdev)
				{
					return player().buddy_device.to_string();
				}
#endif
				return player().device.to_string();
			}

			void poll_motion()
			{
				if (!has_motion_preview() || std::chrono::steady_clock::now() < m_ignore_until)
				{
					m_motion_live = false;
					return;
				}

				const std::string device = motion_device();

				if (device.empty())
				{
					m_motion_live = false;
					return;
				}

				std::array<AnalogSensor, 4> sensors{};
				const std::array<const cfg_sensor*, 4> configs = { &player().config.motion_sensor_x, &player().config.motion_sensor_y, &player().config.motion_sensor_z, &player().config.motion_sensor_g };
				const std::unordered_map<u32, std::string> axis_list = m_handler->get_motion_axis_list();

				for (usz i = 0; i < sensors.size(); i++)
				{
					const std::string axis = configs[i]->axis.to_string();

					for (const auto& [code, name] : axis_list)
					{
						if (name == axis)
						{
							sensors[i].m_keyCode = code;
							sensors[i].m_mirrored = configs[i]->mirrored.get();
							sensors[i].m_shift = static_cast<s16>(configs[i]->shift.get());
							break;
						}
					}
				}

				m_handler->get_motion_sensors(device,
					[this](std::string, motion_preview_values&& values)
					{
						m_motion_values = values;
						m_motion_live = true;
					},
					[this](std::string, motion_preview_values&&)
					{
						m_motion_live = false;
					}, m_motion_values, sensors);
			}

			void paint_sticks(QPainter& p, const QPointF& top_left)
			{
				if (!has_preview())
				{
					return;
				}

				constexpr qreal width = 300.0;
				constexpr qreal size = 136.0;
				const QColor deadzone_color(230, 70, 70);
				const QColor anti_deadzone_color(80, 200, 100);
				const QColor ingame_color(255, 90, 90);
				const bool live = m_live_connected;
				const qreal thumb_max = std::max<u32>(1, m_handler->thumb_max);

				p.save();
				p.setRenderHint(QPainter::Antialiasing, true);

				p.setFont(make_font(20, QFont::Bold, 1.0));
				p.setPen(colors::text_dim);
				p.drawText(QRectF(top_left.x(), top_left.y(), width, 32), Qt::AlignLeft | Qt::AlignVCenter, QCoreApplication::translate("bpm", "Sticks").toUpper());

				const auto stick = [&](qreal x0, const QString& label, int x, int y, u32 deadzone, u32 anti_deadzone, u32 squircle, u32 multiplier_percent)
				{
					const qreal radius = size / 2.0 * 0.9;
					const QPointF c(x0 + size / 2.0, top_left.y() + 44 + size / 2.0);
					const qreal multiplier = multiplier_percent / 100.0;

					// The squircle of the DualShock 3's range
					QPainterPath squircle_path;
					squircle_path.addRoundedRect(QRectF(c.x() - radius, c.y() - radius, radius * 2, radius * 2), 5, 5, Qt::SizeMode::RelativeSize);
					p.setPen(QPen(QColor(255, 255, 255, 60), 1.5));
					p.setBrush(QColor(255, 255, 255, 18));
					p.drawPath(squircle_path);

					// The range of the stick
					p.setBrush(Qt::NoBrush);
					p.setPen(QPen(QColor(255, 255, 255, 150), 1.5));
					p.drawEllipse(c, radius, radius);

					const qreal dz = radius * std::min<qreal>(deadzone / thumb_max, 1.0);
					const qreal adz = radius * std::min<qreal>(anti_deadzone / thumb_max, 1.0);
					p.setPen(QPen(deadzone_color, 1.5));
					p.drawEllipse(c, dz, dz);
					p.setPen(QPen(anti_deadzone_color, 1.5));
					p.drawEllipse(c, adz, adz);

					if (live)
					{
						// The position the game gets after the deadzones and the squircle
						const u16 normal_x = m_handler->NormalizeStickInput(static_cast<u16>(std::abs(x)), deadzone, multiplier_percent, true);
						const u16 normal_y = m_handler->NormalizeStickInput(static_cast<u16>(std::abs(y)), deadzone, multiplier_percent, true);
						u16 real_x = 0;
						u16 real_y = 0;
						f32 angle = 0.0f;
						f32 distance = 0.0f;
						m_handler->convert_stick_values(real_x, real_y, x >= 0 ? normal_x : -normal_x, y >= 0 ? normal_y : -normal_y, deadzone, anti_deadzone, squircle, angle, distance);

						constexpr qreal real_max = 126.0;
						const QPointF ingame(c.x() + std::clamp(radius * (real_x - real_max) / real_max, -radius, radius), c.y() + std::clamp(radius * -(real_y - real_max) / real_max, -radius, radius));
						const QPointF raw(c.x() + std::clamp(radius * x * multiplier / thumb_max, -radius, radius), c.y() + std::clamp(radius * -y * multiplier / thumb_max, -radius, radius));

						p.setPen(Qt::NoPen);
						p.setBrush(colors::blueberry);
						p.drawEllipse(raw, 7, 7);
						p.setBrush(ingame_color);
						p.drawEllipse(ingame, 4, 4);
					}

					p.setFont(make_font(18, QFont::DemiBold));
					p.setPen(colors::text);
					p.drawText(QRectF(x0, top_left.y() + 44 + size + 6, size, 28), Qt::AlignCenter, label);
				};

				const cfg_pad& cfg = player().config;
				const int lx = live ? m_live_values[2] : 0;
				const int ly = live ? m_live_values[3] : 0;
				const int rx = live ? m_live_values[4] : 0;
				const int ry = live ? m_live_values[5] : 0;

				stick(top_left.x(), QCoreApplication::translate("pad_settings_dialog", "Left Stick"), lx, ly, cfg.lstickdeadzone, cfg.lstick_anti_deadzone, cfg.lpadsquircling, cfg.lstickmultiplier);
				stick(top_left.x() + width - size, QCoreApplication::translate("pad_settings_dialog", "Right Stick"), rx, ry, cfg.rstickdeadzone, cfg.rstick_anti_deadzone, cfg.rpadsquircling, cfg.rstickmultiplier);

				// Legend
				const QFont legend_font = make_font(16);
				qreal ly_text = top_left.y() + 44 + size + 44;

				const auto legend = [&](const QColor& color, const QString& text, bool dot)
				{
					p.setPen(dot ? Qt::NoPen : QPen(color, 2.0));
					p.setBrush(dot ? color : Qt::NoBrush);
					p.drawEllipse(QPointF(top_left.x() + 8, ly_text + 12), 6, 6);
					p.setFont(legend_font);
					p.setPen(colors::text_dim);
					p.drawText(QRectF(top_left.x() + 24, ly_text, width - 24, 24), Qt::AlignLeft | Qt::AlignVCenter, text);
					ly_text += 26;
				};

				legend(colors::blueberry, QCoreApplication::translate("bpm", "Stick position"), true);
				legend(ingame_color, QCoreApplication::translate("bpm", "Position in the game"), true);
				legend(deadzone_color, QCoreApplication::translate("bpm", "Deadzone"), false);
				legend(anti_deadzone_color, QCoreApplication::translate("bpm", "Anti-deadzone"), false);

				p.restore();
			}

			void paint_motion(QPainter& p, const QPointF& top_left)
			{
				constexpr qreal width = 300.0;
				constexpr qreal row_h = 58.0;
				constexpr qreal bar_h = 12.0;
				constexpr qreal label_w = 34.0;
				constexpr qreal value_w = 64.0;
				constexpr qreal center = 512.0;
				constexpr qreal range = 512.0;

				p.save();

				p.setFont(make_font(20, QFont::Bold, 1.0));
				p.setPen(colors::text_dim);
				p.drawText(QRectF(top_left.x(), top_left.y(), width, 32), Qt::AlignLeft | Qt::AlignVCenter, QCoreApplication::translate("bpm", "Motion Sensors").toUpper());

				static constexpr std::array<const char*, 4> names = { "X", "Y", "Z", "G" };
				const QFont label_font = make_font(20, QFont::DemiBold);
				const QFont value_font = make_font(18);

				for (usz i = 0; i < names.size(); i++)
				{
					const qreal y = top_left.y() + 44 + i * row_h;
					const QRectF bar(top_left.x() + label_w, y + (32 - bar_h) / 2, width - label_w - value_w, bar_h);
					const qreal value = m_motion_live ? m_motion_values[i] : center;
					const qreal offset = std::clamp((value - center) / range, -1.0, 1.0);

					p.setFont(label_font);
					p.setPen(colors::text);
					p.drawText(QRectF(top_left.x(), y, label_w, 32), Qt::AlignLeft | Qt::AlignVCenter, QString::fromLatin1(names[i]));

					p.setPen(Qt::NoPen);
					p.setBrush(QColor(255, 255, 255, 35));
					p.drawRoundedRect(bar, bar_h / 2, bar_h / 2);

					// Fill from the center towards the current value
					if (m_motion_live)
					{
						const qreal mid = bar.center().x();
						const qreal end = mid + offset * bar.width() / 2;
						p.setBrush(colors::blueberry);
						p.drawRoundedRect(QRectF(std::min(mid, end), bar.top(), std::max(std::abs(end - mid), bar_h), bar_h), bar_h / 2, bar_h / 2);
					}

					p.setBrush(QColor(255, 255, 255, 120));
					p.drawRect(QRectF(bar.center().x() - 1, bar.top() - 3, 2, bar_h + 6));

					p.setFont(value_font);
					p.setPen(colors::text_dim);
					p.drawText(QRectF(bar.right(), y, value_w, 32), Qt::AlignRight | Qt::AlignVCenter, m_motion_live ? QString::number(m_motion_values[i]) : QStringLiteral("-"));
				}

				if (!m_motion_live)
				{
					p.setFont(make_font(18));
					p.setPen(colors::text_dim);
					p.drawText(QRectF(top_left.x(), top_left.y() + 44 + names.size() * row_h, width, 60), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
						motion_device().empty() ? QCoreApplication::translate("bpm", "No motion device selected") : QCoreApplication::translate("bpm", "No motion data"));
				}

				p.restore();
			}

			void update_handler()
			{
				m_live_first = true;
				m_live_buttons.clear();
				m_live_values = {};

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
					make_dropdown(item, [this]()
					{
						std::vector<QString> names;
						for (const std::string& handler : player().handler.to_list()) names.push_back(QString::fromStdString(handler));
						return names;
					}, [this]()
					{
						const std::vector<std::string> handlers = player().handler.to_list();
						const auto it = std::find(handlers.cbegin(), handlers.cend(), player().handler.to_string());
						return it == handlers.cend() ? -1 : static_cast<int>(std::distance(handlers.cbegin(), it));
					});
					items.push_back(std::move(item));
				}

				{
					list_item item;
					item.label = tr_pad("Devices");
					item.enabled = [this]() { return !m_devices.empty(); };
					item.value = [this]()
					{
						const std::string device = player().device.to_string();
						return device.empty() ? QCoreApplication::translate("pad_settings_dialog", "No Device Detected") : QString::fromStdString(device);
					};
					item.change = [this](int dir)
					{
						update_handler();

						if (m_devices.empty()) return;

						const auto it = std::find(m_devices.cbegin(), m_devices.cend(), player().device.to_string());
						const int index = it == m_devices.cend() ? 0 : static_cast<int>(std::distance(m_devices.cbegin(), it));
						player().device.from_string(m_devices[wrap(index + dir, static_cast<int>(m_devices.size()))]);
					};
					make_dropdown(item, [this]()
					{
						update_handler();
						std::vector<QString> names;
						for (const std::string& device : m_devices) names.push_back(QString::fromStdString(device));
						return names;
					}, [this]()
					{
						const auto it = std::find(m_devices.cbegin(), m_devices.cend(), player().device.to_string());
						return it == m_devices.cend() ? 0 : static_cast<int>(std::distance(m_devices.cbegin(), it));
					});
					items.push_back(std::move(item));
				}

				if (!m_handler || m_handler->m_type == pad_handler::null)
				{
					return items;
				}

#ifdef HAVE_LIBEVDEV
				if (m_handler->m_type == pad_handler::evdev && m_handler->has_motion())
				{
					add_motion_device_item(items);
				}
#endif

				add_device_class_items(items);

				QString group;

				for (const binding_desc& desc : binding_table())
				{
					if (desc.entry == &cfg_pad::pressure_intensity_button && !m_handler->has_pressure_intensity_button()) continue;
					if (desc.entry == &cfg_pad::analog_limiter_button && !m_handler->has_analog_limiter_button()) continue;
					if (desc.entry == &cfg_pad::orientation_reset_button && !m_handler->has_orientation()) continue;
					if (is_skateboard_binding(desc.entry) && player().config.device_class_type.get() != CELL_PAD_PCLASS_TYPE_SKATEBOARD) continue;

					if (tr_bpm(desc.group) != group)
					{
						group = tr_bpm(desc.group);
						items.push_back({ .label = group, .is_header = true });
					}

					cfg::string* entry = &(player().config.*desc.entry);
					const QString label = tr_bpm(desc.label);

					list_item item;
					item.label = label;
					item.description = QCoreApplication::translate("bpm", "Select to bind a new button. Square clears the binding.");
					item.value = [entry]()
					{
						const QString text = QString::fromStdString(entry->to_string());
						return text.isEmpty() ? QCoreApplication::translate("bpm", "-") : QString(text).replace(",", ", ").replace("&", " + ");
					};
					item.activate = [this, entry, text = group + QStringLiteral(": ") + label]()
					{
						start_capture(entry, text);
					};
					m_item_entries.resize(items.size());
					m_item_entries.push_back(entry);
					items.push_back(std::move(item));
				}

				add_option_items(items);

				items.push_back({ .label = QCoreApplication::translate("bpm", "Configuration"), .is_header = true });

				list_item reset;
				reset.label = QCoreApplication::translate("bpm", "Restore defaults");
				reset.description = QCoreApplication::translate("bpm", "Resets all bindings of this player to the defaults of the handler.");
				reset.is_danger = true;
				reset.activate = [this]()
				{
					m_window.ask(QCoreApplication::translate("bpm", "Restore Defaults"), QCoreApplication::translate("bpm", "Reset all bindings of player %0?").arg(m_player + 1), QCoreApplication::translate("bpm", "Reset"), [this]()
					{
						player().config.from_default();
						pad_thread::InitPadConfig(player().config, player().handler, m_handler);
					}, true);
				};
				items.push_back(std::move(reset));

				return items;
			}

#ifdef HAVE_LIBEVDEV
			void add_motion_device_item(std::vector<list_item>& items)
			{
				// The first entry disables the motion device
				const auto motion_devices = [this]()
				{
					std::vector<std::string> devices{ std::string() };

					for (const pad_list_entry& entry : m_handler->list_devices())
					{
						if (entry.is_buddy_only)
						{
							devices.push_back(entry.name);
						}
					}

					return devices;
				};

				const auto current_index = [this, motion_devices]()
				{
					const std::vector<std::string> devices = motion_devices();
					const auto it = std::find(devices.cbegin(), devices.cend(), player().buddy_device.to_string());
					return it == devices.cend() ? 0 : static_cast<int>(std::distance(devices.cbegin(), it));
				};

				const auto device_name = [](const std::string& device)
				{
					return device.empty() ? QCoreApplication::translate("pad_motion_settings_dialog", "Disabled") : QString::fromStdString(device);
				};

				list_item item;
				item.label = QCoreApplication::translate("bpm", "Motion Device");
				item.description = plain_tooltip(Tooltips().gamepad_settings.motion_controls);
				item.value = [this, device_name]() { return device_name(player().buddy_device.to_string()); };
				item.change = [this, motion_devices, current_index](int dir)
				{
					const std::vector<std::string> devices = motion_devices();
					player().buddy_device.from_string(devices[wrap(current_index() + dir, static_cast<int>(devices.size()))]);
				};
				make_dropdown(item, [motion_devices, device_name]()
				{
					std::vector<QString> names;
					for (const std::string& device : motion_devices()) names.push_back(device_name(device));
					return names;
				}, current_index);
				items.push_back(std::move(item));
			}
#endif

			static int device_class_index(u32 class_id)
			{
				const auto& table = device_class_table();
				const auto it = std::find_if(table.cbegin(), table.cend(), [class_id](const device_class_desc& desc) { return desc.id == class_id; });
				return it == table.cend() ? -1 : static_cast<int>(std::distance(table.cbegin(), it));
			}

			int product_index() const
			{
				const cfg_pad& cfg = player().config;
				const std::vector<::input::product_info> products = ::input::get_products_by_class(cfg.device_class_type.get());

				for (usz i = 0; i < products.size(); i++)
				{
					if (products[i].vendor_id == cfg.vendor_id.get() && products[i].product_id == cfg.product_id.get())
					{
						return static_cast<int>(i);
					}
				}

				return -1;
			}

			void set_product(const ::input::product_info& info)
			{
				player().config.vendor_id.set(info.vendor_id);
				player().config.product_id.set(info.product_id);
			}

			void add_device_class_items(std::vector<list_item>& items)
			{
				{
					list_item item;
					item.label = tr_pad("Device Class");
					item.description = QCoreApplication::translate("bpm", "The type of controller the game sees. Use it for guitars, drums, turntables and other special controllers.");
					item.value = [this]()
					{
						const int index = device_class_index(player().config.device_class_type.get());
						return index < 0 ? QString::number(player().config.device_class_type.get()) : tr_pad(device_class_table()[index].name);
					};
					item.change = [this](int dir)
					{
						const auto& table = device_class_table();
						const int index = device_class_index(player().config.device_class_type.get());
						const u32 class_id = table[wrap(std::max(index, 0) + (index < 0 ? 0 : dir), static_cast<int>(table.size()))].id;

						player().config.device_class_type.set(class_id);

						// Pick the default product of the new class
						if (const std::vector<::input::product_info> products = ::input::get_products_by_class(class_id); !products.empty())
						{
							set_product(products.front());
						}

						rebuild();
					};
					make_dropdown(item, []()
					{
						std::vector<QString> names;
						for (const device_class_desc& desc : device_class_table()) names.push_back(tr_pad(desc.name));
						return names;
					}, [this]()
					{
						return device_class_index(player().config.device_class_type.get());
					});
					items.push_back(std::move(item));
				}

				{
					list_item item;
					item.label = QCoreApplication::translate("bpm", "Product");
					item.description = QCoreApplication::translate("bpm", "The specific controller model of the selected device class.");
					item.enabled = [this]() { return ::input::get_products_by_class(player().config.device_class_type.get()).size() > 1; };
					item.value = [this]()
					{
						const std::vector<::input::product_info> products = ::input::get_products_by_class(player().config.device_class_type.get());
						const int index = product_index();

						if (index >= 0) return product_name(products[index].type);
						if (!products.empty()) return product_name(products.front().type);
						return QCoreApplication::translate("bpm", "-");
					};
					item.change = [this](int dir)
					{
						const std::vector<::input::product_info> products = ::input::get_products_by_class(player().config.device_class_type.get());

						if (products.empty()) return;

						const int index = product_index();
						set_product(products[wrap(std::max(index, 0) + (index < 0 ? 0 : dir), static_cast<int>(products.size()))]);
					};
					make_dropdown(item, [this]()
					{
						std::vector<QString> names;
						for (const ::input::product_info& product : ::input::get_products_by_class(player().config.device_class_type.get())) names.push_back(product_name(product.type));
						return names;
					}, [this]()
					{
						return std::max(product_index(), 0);
					});
					items.push_back(std::move(item));
				}
			}

			template <typename T>
			list_item make_number_item(const QString& label, const QString& description, T cfg_pad::* member, s64 min, s64 max, s64 step, std::function<QString(s64)> format)
			{
				list_item item;
				item.label = label;
				item.description = description;
				item.value = [this, member, format = std::move(format)]()
				{
					return format(static_cast<s64>((player().config.*member).get()));
				};
				item.slider = [this, member, min, max]()
				{
					return std::clamp((static_cast<qreal>((player().config.*member).get()) - min) / std::max<qreal>(1.0, max - min), 0.0, 1.0);
				};
				const s64 fine = max - min <= 4096 ? 1 : std::max<s64>(1, step / 10);

				const auto apply_step = [this, member, min, max](int dir, s64 size)
				{
					auto& entry = player().config.*member;
					const s64 value = static_cast<s64>(entry.get());

					// Snap to the step size
					const s64 next = static_cast<s64>(std::round((value + dir * size) / static_cast<f64>(size))) * size;
					entry.set(static_cast<u64>(std::clamp(next, min, max)));
				};

				item.change = [apply_step, fine](int dir) { apply_step(dir, fine); };

				if (step > fine)
				{
					item.change_coarse = [apply_step, step](int dir) { apply_step(dir, step); };
				}

				return item;
			}

			list_item make_toggle_item(const QString& label, const QString& description, cfg::_bool cfg_pad::* member)
			{
				list_item item;
				item.label = label;
				item.description = description;
				item.checked = [this, member]() { return (player().config.*member).get(); };
				item.change = [this, member](int)
				{
					auto& entry = player().config.*member;
					entry.set(!entry.get());
				};
				return item;
			}

			void add_option_items(std::vector<list_item>& items)
			{
				const Tooltips t;
				const auto tr = [](const char* text) { return QCoreApplication::translate("bpm", text); };

				const auto percent_of = [](s64 range)
				{
					return [range](s64 value) { return QStringLiteral("%0%").arg(std::round(value * 100.0 / std::max<s64>(1, range))); };
				};
				const auto factor = [](s64 value) { return QString::number(value / 100.0, 'f', 2); };
				const auto number = [](s64 value) { return QString::number(value); };
				const auto percent = [](s64 value) { return QStringLiteral("%0%").arg(value); };

				const s64 thumb_max = m_handler->thumb_max;
				const s64 trigger_max = m_handler->trigger_max;
				const s64 thumb_step = std::max<s64>(1, thumb_max / 100);
				const s64 trigger_step = std::max<s64>(1, trigger_max / 100);

				// Sticks
				items.push_back({ .label = tr("Sticks"), .is_header = true });

				items.push_back(make_number_item(tr("Left Stick Multiplier"), plain_tooltip(t.gamepad_settings.stick_multiplier), &cfg_pad::lstickmultiplier, 0, 200, 5, factor));
				items.push_back(make_number_item(tr("Right Stick Multiplier"), plain_tooltip(t.gamepad_settings.stick_multiplier), &cfg_pad::rstickmultiplier, 0, 200, 5, factor));

				if (m_handler->has_deadzones())
				{
					items.push_back(make_number_item(tr("Left Stick Deadzone"), plain_tooltip(t.gamepad_settings.stick_deadzones), &cfg_pad::lstickdeadzone, 0, thumb_max, thumb_step, percent_of(thumb_max)));
					items.push_back(make_number_item(tr("Right Stick Deadzone"), plain_tooltip(t.gamepad_settings.stick_deadzones), &cfg_pad::rstickdeadzone, 0, thumb_max, thumb_step, percent_of(thumb_max)));
					items.push_back(make_number_item(tr("Left Stick Anti-Deadzone"), plain_tooltip(t.gamepad_settings.stick_deadzones), &cfg_pad::lstick_anti_deadzone, 0, thumb_max, thumb_step, percent_of(thumb_max)));
					items.push_back(make_number_item(tr("Right Stick Anti-Deadzone"), plain_tooltip(t.gamepad_settings.stick_deadzones), &cfg_pad::rstick_anti_deadzone, 0, thumb_max, thumb_step, percent_of(thumb_max)));
				}

				items.push_back(make_number_item(tr("Left Stick Squircle Factor"), plain_tooltip(t.gamepad_settings.squircle_factor), &cfg_pad::lpadsquircling, 0, 10000, 250, number));
				items.push_back(make_number_item(tr("Right Stick Squircle Factor"), plain_tooltip(t.gamepad_settings.squircle_factor), &cfg_pad::rpadsquircling, 0, 10000, 250, number));

				if (m_handler->has_analog_limiter_button())
				{
					items.push_back(make_toggle_item(tr("Analog Limiter Toggle Mode"), plain_tooltip(t.gamepad_settings.analog_limiter), &cfg_pad::analog_limiter_toggle_mode));
				}

				// Triggers
				if (m_handler->has_deadzones())
				{
					items.push_back({ .label = tr("Triggers"), .is_header = true });
					items.push_back(make_number_item(tr("Left Trigger Threshold"), plain_tooltip(t.gamepad_settings.trigger_deadzones), &cfg_pad::ltriggerthreshold, 0, trigger_max, trigger_step, percent_of(trigger_max)));
					items.push_back(make_number_item(tr("Right Trigger Threshold"), plain_tooltip(t.gamepad_settings.trigger_deadzones), &cfg_pad::rtriggerthreshold, 0, trigger_max, trigger_step, percent_of(trigger_max)));
				}

				// Pressure sensitive buttons
				items.push_back({ .label = tr("Pressure Sensitivity"), .is_header = true });

				if (m_handler->has_pressure_intensity_button())
				{
					items.push_back(make_number_item(tr("Pressure Intensity"), plain_tooltip(t.gamepad_settings.pressure_intensity), &cfg_pad::pressure_intensity, 0, 100, 5, percent));
					items.push_back(make_toggle_item(tr("Pressure Intensity Toggle Mode"), plain_tooltip(t.gamepad_settings.pressure_intensity), &cfg_pad::pressure_intensity_toggle_mode));
				}

				items.push_back(make_number_item(tr("Pressure Intensity Deadzone"), plain_tooltip(t.gamepad_settings.pressure_deadzone), &cfg_pad::pressure_intensity_deadzone, 0, 255, 5, percent_of(255)));

				// Motion
				if (m_handler->has_orientation())
				{
					items.push_back({ .label = tr("Motion"), .is_header = true });
					items.push_back(make_toggle_item(tr("Orientation Enabled"), plain_tooltip(t.gamepad_settings.orientation_reset), &cfg_pad::orientation_enabled));
				}

				// Vibration
				if (m_handler->has_rumble())
				{
					items.push_back({ .label = tr("Vibration"), .is_header = true });
					items.push_back(make_number_item(tr("Large Motor Multiplier"), plain_tooltip(t.gamepad_settings.vibration), &cfg_pad::multiplier_vibration_motor_large, 0, 200, 10, percent));
					items.push_back(make_number_item(tr("Small Motor Multiplier"), plain_tooltip(t.gamepad_settings.vibration), &cfg_pad::multiplier_vibration_motor_small, 0, 200, 10, percent));
					items.push_back(make_number_item(tr("Vibration Threshold"), plain_tooltip(t.gamepad_settings.vibration), &cfg_pad::vibration_threshold, 0, 255, 1, number));
					items.push_back(make_toggle_item(tr("Switch Vibration Motors"), plain_tooltip(t.gamepad_settings.vibration), &cfg_pad::switch_vibration_motors));
				}

				// LEDs and battery
				const bool has_battery_status = m_handler->has_battery() && m_handler->has_battery_led();

				if (m_handler->has_rgb() || m_handler->has_player_led() || has_battery_status)
				{
					items.push_back({ .label = tr("LED"), .is_header = true });

					if (m_handler->has_rgb())
					{
						const QString desc = tr("The color of the controller's light bar.");
						items.push_back(make_number_item(tr("LED Color: Red"), desc, &cfg_pad::colorR, 0, 255, 5, number));
						items.push_back(make_number_item(tr("LED Color: Green"), desc, &cfg_pad::colorG, 0, 255, 5, number));
						items.push_back(make_number_item(tr("LED Color: Blue"), desc, &cfg_pad::colorB, 0, 255, 5, number));
					}

					if (m_handler->has_player_led())
					{
						items.push_back(make_toggle_item(tr("Player LED"), tr("Shows the player number on the controller's player LEDs."), &cfg_pad::player_led_enabled));
					}

					if (has_battery_status)
					{
						items.push_back(make_toggle_item(tr("Blink LED When Battery Is Low"), tr("Blinks the LED when the battery is below 20%."), &cfg_pad::led_low_battery_blink));
						items.push_back(make_toggle_item(tr("Use LED as a Battery Indicator"), tr("Shows the battery level with the color of the LED."), &cfg_pad::led_battery_indicator));

						if (m_handler->has_rgb())
						{
							items.push_back(make_number_item(tr("Battery Indicator Brightness"), tr("The brightness of the LED while it is used as a battery indicator."), &cfg_pad::led_battery_indicator_brightness, 0, 100, 5, percent));
						}
					}
				}

				// Keyboard and mouse
				if (m_handler->m_type == pad_handler::keyboard)
				{
					items.push_back({ .label = tr("Mouse"), .is_header = true });

					{
						list_item item;
						item.label = tr("Mouse Movement Mode");
						item.description = plain_tooltip(t.gamepad_settings.mouse_movement);
						item.value = [this]()
						{
							return player().config.mouse_move_mode.get() == mouse_movement_mode::absolute ? tr_pad("Absolute") : tr_pad("Relative");
						};
						item.change = [this](int)
						{
							auto& mode = player().config.mouse_move_mode;
							mode.set(mode.get() == mouse_movement_mode::absolute ? mouse_movement_mode::relative : mouse_movement_mode::absolute);
						};
						make_dropdown(item, []()
						{
							return std::vector<QString>{ tr_pad("Relative"), tr_pad("Absolute") };
						}, [this]()
						{
							return player().config.mouse_move_mode.get() == mouse_movement_mode::absolute ? 1 : 0;
						});
						items.push_back(std::move(item));
					}

					items.push_back(make_number_item(tr("Mouse Deadzone X"), plain_tooltip(t.gamepad_settings.mouse_deadzones), &cfg_pad::mouse_deadzone_x, 0, 255, 5, number));
					items.push_back(make_number_item(tr("Mouse Deadzone Y"), plain_tooltip(t.gamepad_settings.mouse_deadzones), &cfg_pad::mouse_deadzone_y, 0, 255, 5, number));
					items.push_back(make_number_item(tr("Mouse Acceleration X"), plain_tooltip(t.gamepad_settings.mouse_acceleration), &cfg_pad::mouse_acceleration_x, 0, 1000, 10, factor));
					items.push_back(make_number_item(tr("Mouse Acceleration Y"), plain_tooltip(t.gamepad_settings.mouse_acceleration), &cfg_pad::mouse_acceleration_y, 0, 1000, 10, factor));
					items.push_back(make_number_item(tr("Left Stick Interpolation"), plain_tooltip(t.gamepad_settings.stick_lerp), &cfg_pad::l_stick_lerp_factor, 0, 100, 5, factor));
					items.push_back(make_number_item(tr("Right Stick Interpolation"), plain_tooltip(t.gamepad_settings.stick_lerp), &cfg_pad::r_stick_lerp_factor, 0, 100, 5, factor));
				}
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
				m_live_first = true;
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

			QImage m_svg_cache;
			std::map<std::string, QRectF> m_svg_bounds;
			std::map<std::string, u16> m_live_buttons;
			pad_preview_values m_live_values{};
			motion_preview_values m_motion_values{ DEFAULT_MOTION_X, DEFAULT_MOTION_Y, DEFAULT_MOTION_Z, DEFAULT_MOTION_G };
			bool m_motion_live = false;
			bool m_live_connected = false;
			bool m_live_first = true;
			bool m_testing = false;
			double m_exit_hold = 0.0;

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
