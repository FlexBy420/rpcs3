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
			};
			return table;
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

			static constexpr double exit_hold_time = 2.0;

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

					if (live)
					{
						value = std::max(value, pressed(player().config.*entry));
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
					p.drawText(QRectF(bar.left(), bar.top() - 34, bar.width(), 28), Qt::AlignCenter, live ? QStringLiteral("%0  %1%").arg(label).arg(static_cast<int>(value * 100)) : label);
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
						return device.empty() ? QCoreApplication::translate("bpm", "No Device Detected") : QString::fromStdString(device);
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
