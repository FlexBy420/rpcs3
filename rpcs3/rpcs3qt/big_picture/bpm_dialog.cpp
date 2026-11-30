#include "stdafx.h"
#include "bpm_dialog.h"
#include "bpm_window.h"

#include <QCoreApplication>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QPainter>

#include "Emu/localized_string.h"

#include <algorithm>
#include <cmath>

namespace bpm
{
	message_dialog::message_dialog(window& win, QString title, QString text, std::vector<dialog_button> buttons, usz cancel_index, ui_sound sound)
		: page(win)
		, m_title(std::move(title))
		, m_text(std::move(text))
		, m_buttons(std::move(buttons))
		, m_cancel_index(cancel_index)
		, m_sound(sound)
	{
		if (m_buttons.empty())
		{
			m_buttons.push_back({ QCoreApplication::translate("bpm", "OK"), nullptr });
		}
	}

	void message_dialog::on_enter()
	{
		if (!std::exchange(m_sound_played, true))
		{
			play_ui_sound(m_sound);
		}
	}

	void message_dialog::update(double dt)
	{
		m_anim = approach(m_anim, 1.0, dt, 12.0);
		m_text_scroll = approach(m_text_scroll, m_text_scroll_target, dt, 16.0);
	}

	void message_dialog::choose(usz index)
	{
		if (m_done || index >= m_buttons.size())
		{
			return;
		}

		m_done = true;

		// The dialog is gone before the action runs. The action may open new pages.
		const std::function<void()> action = m_buttons[index].action;
		window& win = m_window;
		win.pop_page();

		if (action)
		{
			action();
		}

		win.refresh_current_page();
	}

	void message_dialog::on_button(button btn, bool /*is_repeat*/)
	{
		switch (btn)
		{
		case button::up:
		case button::down:
		case button::l2:
		case button::r2:
		{
			// Scroll long texts
			const qreal step = (btn == button::l2 || btn == button::r2) ? 300.0 : 60.0;
			const qreal dir = (btn == button::down || btn == button::r2) ? 1.0 : -1.0;
			m_text_scroll_target = std::clamp(m_text_scroll_target + dir * step, 0.0, m_text_max_scroll);
			break;
		}
		case button::left:
			if (m_selected > 0)
			{
				m_selected--;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::right:
			if (m_selected + 1 < m_buttons.size())
			{
				m_selected++;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::confirm:
			play_ui_sound(ui_sound::accept);
			choose(m_selected);
			break;
		case button::cancel:
			play_ui_sound(ui_sound::cancel);
			if (m_cancel_index < m_buttons.size())
			{
				choose(m_cancel_index);
			}
			else if (m_buttons.size() == 1)
			{
				choose(0);
			}
			break;
		default:
			break;
		}
	}

	std::vector<hint> message_dialog::hints() const
	{
		std::vector<hint> result;

		if (m_text_max_scroll > 0.0)
		{
			result.push_back({ button::down, QCoreApplication::translate("bpm", "Scroll") });
		}

		result.push_back({ button::confirm, QCoreApplication::translate("bpm", "Select") });

		if (m_cancel_index < m_buttons.size() || m_buttons.size() == 1)
		{
			result.push_back({ button::cancel, QCoreApplication::translate("bpm", "Back") });
		}

		return result;
	}

	void message_dialog::paint(QPainter& p, const QSizeF& size)
	{
		const qreal t = ease_out_cubic(m_anim);

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, static_cast<int>(150 * t)));

		const QFont button_font = make_font(24, QFont::Bold, 1.0);
		std::vector<qreal> button_widths;
		qreal buttons_w = 0.0;
		for (const dialog_button& b : m_buttons)
		{
			button_widths.push_back(std::max(160.0, text_width(p, button_font, b.text.toUpper()) + 70));
			buttons_w += button_widths.back() + 24;
		}

		const qreal w = std::min(size.width() - 100.0, std::max(std::min(1000.0, size.width() - 200.0), buttons_w + 100 - 24));
		const QFont text_font = make_font(24);
		const qreal full_text_h = text_height(p, text_font, m_text, w - 100);
		const qreal max_text_h = std::max(120.0, size.height() - 420.0);
		const qreal text_h = std::min(max_text_h, full_text_h);
		m_text_max_scroll = std::max(0.0, full_text_h - text_h);
		m_text_scroll_target = std::min(m_text_scroll_target, m_text_max_scroll);
		const qreal h = 100 + text_h + 40 + 76 + 50;

		p.setOpacity(p.opacity() * t);
		p.translate(0, (1.0 - t) * 30.0);

		const QRectF box((size.width() - w) / 2.0, (size.height() - h) / 2.0 - 20, w, h);
		draw_panel(p, box, 18, 250);
		p.fillRect(QRectF(box.left() + 18, box.top(), box.width() - 36, 3), m_sound == ui_sound::error ? colors::danger : colors::accent);

		p.setPen(colors::text);
		p.setFont(make_font(34, QFont::Bold));
		p.drawText(QRectF(box.left() + 50, box.top() + 30, w - 100, 50), Qt::AlignLeft | Qt::AlignVCenter, m_title);

		{
			const QRectF text_rect(box.left() + 50, box.top() + 100, w - 100, text_h);
			p.save();
			p.setClipRect(text_rect.adjusted(-4, -4, 4, 4), Qt::IntersectClip);
			p.setFont(text_font);
			p.setPen(QColor(220, 225, 232));
			p.drawText(QRectF(text_rect.left(), text_rect.top() - m_text_scroll, text_rect.width(), full_text_h + 20), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_text);
			p.restore();

			if (m_text_max_scroll > 0.0)
			{
				const qreal thumb_h = std::max(30.0, text_h * text_h / (text_h + m_text_max_scroll));
				const qreal thumb_y = text_rect.top() + (text_h - thumb_h) * (m_text_scroll / m_text_max_scroll);
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(255, 255, 255, 40));
				p.drawRoundedRect(QRectF(box.right() - 30, text_rect.top(), 5, text_h), 2.5, 2.5);
				p.setBrush(colors::blueberry);
				p.drawRoundedRect(QRectF(box.right() - 30, thumb_y, 5, thumb_h), 2.5, 2.5);
			}
		}

		// Buttons, right aligned
		p.setFont(button_font);

		qreal x = box.right() - 50;
		const qreal by = box.bottom() - 50 - 66;

		for (usz i = m_buttons.size(); i-- > 0;)
		{
			const QString text = m_buttons[i].text.toUpper();
			const qreal bw = button_widths[i];
			const QRectF rect(x - bw, by, bw, 66);
			const QColor fg = draw_button_plate(p, rect, i == m_selected ? 1.0 : 0.0, m_buttons[i].style);
			p.setPen(fg);
			p.setFont(button_font);
			p.drawText(rect, Qt::AlignCenter | Qt::TextDontClip, text);
			x -= bw + 24;
		}

		p.restore();
	}

	// Dropdown list
	choice_dialog::choice_dialog(window& win, QString title, std::vector<QString> choices, int current, std::function<void(int)> chosen)
		: page(win)
		, m_title(std::move(title))
		, m_choices(std::move(choices))
		, m_current(current)
		, m_selected(std::clamp(current, 0, std::max(0, static_cast<int>(m_choices.size()) - 1)))
		, m_chosen(std::move(chosen))
	{
	}

	void choice_dialog::update(double dt)
	{
		m_anim = approach(m_anim, 1.0, dt, 14.0);
	}

	void choice_dialog::on_button(button btn, bool /*is_repeat*/)
	{
		const int count = static_cast<int>(m_choices.size());

		switch (btn)
		{
		case button::up:
			if (m_selected > 0) { m_selected--; play_ui_sound(ui_sound::cursor); }
			break;
		case button::down:
			if (m_selected + 1 < count) { m_selected++; play_ui_sound(ui_sound::cursor); }
			break;
		case button::l1:
		case button::l2:
			m_selected = std::max(0, m_selected - 8);
			play_ui_sound(ui_sound::cursor);
			break;
		case button::r1:
		case button::r2:
			m_selected = std::min(count - 1, m_selected + 8);
			play_ui_sound(ui_sound::cursor);
			break;
		case button::confirm:
		{
			if (m_done) break;
			m_done = true;
			play_ui_sound(ui_sound::accept);
			const auto chosen = m_chosen;
			const int index = m_selected;
			window& win = m_window;
			win.pop_page();
			if (chosen) chosen(index);
			win.refresh_current_page();
			break;
		}
		case button::cancel:
			if (m_done) break;
			m_done = true;
			play_ui_sound(ui_sound::cancel);
			m_window.pop_page();
			break;
		default:
			break;
		}
	}

	std::vector<hint> choice_dialog::hints() const
	{
		return { { button::confirm, QCoreApplication::translate("bpm", "Select") }, { button::cancel, QCoreApplication::translate("bpm", "Back") } };
	}

	void choice_dialog::paint(QPainter& p, const QSizeF& size)
	{
		const qreal t = ease_out_cubic(m_anim);

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, static_cast<int>(150 * t)));
		p.setOpacity(p.opacity() * t);

		const QFont font = make_font(25);
		qreal w = 560.0;
		for (const QString& choice : m_choices)
		{
			w = std::max(w, text_width(p, font, choice) + 140);
		}
		w = std::min(w, size.width() - 200);

		const qreal item_h = 62.0;
		const int visible = std::min(static_cast<int>(m_choices.size()), 10);
		const qreal h = 90 + visible * item_h + 20;
		const QRectF box((size.width() - w) / 2, (size.height() - h) / 2 - 20, w, h);

		p.setPen(QPen(QColor(0x68, 0x6D, 0xE0, 90), 1.0));
		p.setBrush(QColor(0x19, 0x1F, 0x36));
		p.drawRoundedRect(box, 10, 10);

		p.setPen(colors::text);
		p.setFont(make_font(28, QFont::Bold));
		p.drawText(QRectF(box.left() + 30, box.top() + 20, w - 60, 50), Qt::AlignLeft | Qt::AlignVCenter, m_title);

		// Keep the selection visible
		const qreal target = std::clamp(static_cast<qreal>(m_selected) - visible / 2, 0.0, std::max(0.0, static_cast<qreal>(m_choices.size() - visible)));
		m_scroll = approach(m_scroll, target, 1.0 / 60.0, 18.0);

		const QRectF list(box.left() + 14, box.top() + 86, w - 28, visible * item_h);
		p.save();
		p.setClipRect(list);

		for (int i = 0; i < static_cast<int>(m_choices.size()); i++)
		{
			const qreal y = list.top() + (i - m_scroll) * item_h;
			if (y + item_h < list.top() || y > list.bottom()) continue;

			const QRectF row(list.left(), y + 3, list.width(), item_h - 6);

			if (i == m_selected)
			{
				p.setPen(QPen(colors::blueberry, 2.5));
				p.setBrush(QColor(0x2A, 0x33, 0x60));
				p.drawRoundedRect(row, 6, 6);
			}

			// The current value has a check mark
			if (i == m_current)
			{
				QPen check(colors::blueberry, 3.5);
				check.setCapStyle(Qt::RoundCap);
				check.setJoinStyle(Qt::RoundJoin);
				p.setPen(check);
				p.setBrush(Qt::NoBrush);
				const qreal cx = row.left() + 26, cy = row.center().y();
				p.drawPolyline(QPolygonF({ QPointF(cx - 9, cy), QPointF(cx - 2, cy + 7), QPointF(cx + 10, cy - 8) }));
			}

			p.setPen(colors::text);
			p.setFont(font);
			p.drawText(row.adjusted(56, 0, -20, 0), Qt::AlignLeft | Qt::AlignVCenter, m_choices[i]);
		}

		p.restore();
		p.restore();
	}

	busy_dialog::busy_dialog(window& win, QString text)
		: page(win)
		, m_text(std::move(text))
	{
	}

	void busy_dialog::update(double dt)
	{
		m_time += dt;
	}

	void busy_dialog::paint(QPainter& p, const QSizeF& size)
	{
		// Don't flash for quick operations
		const qreal t = ease_out_cubic(std::clamp((m_time - 0.15) / 0.25, 0.0, 1.0));

		if (t <= 0.0)
		{
			return;
		}

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setOpacity(p.opacity() * t);
		p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, 150));

		const QRectF box((size.width() - 700) / 2.0, size.height() / 2.0 - 110, 700, 200);
		draw_panel(p, box, 18, 240);

		const QPointF center(box.center().x(), box.top() + 70);
		QPen pen(QColor(255, 255, 255, 230), 5.0);
		pen.setCapStyle(Qt::RoundCap);
		p.setPen(pen);
		p.drawArc(QRectF(center.x() - 22, center.y() - 22, 44, 44), static_cast<int>(-m_time * 360.0 * 16.0), 100 * 16);

		p.setPen(colors::text);
		p.setFont(make_font(24, QFont::DemiBold));
		p.drawText(QRectF(box.left() + 30, center.y() + 40, box.width() - 60, 50), Qt::AlignCenter | Qt::TextWordWrap, m_text);
		p.restore();
	}

	// On-screen keyboard
	namespace
	{
		// [row][column][layer] = { normal, shifted }. Taken from the latin panel of the native OSK.
		struct osk_key
		{
			const char16_t* normal;
			const char16_t* shifted;
		};

		const osk_key s_osk_keys[4][10][3] =
		{
			{
				{ { u"1", u"!" }, { u"à", u"À" }, { u"!", u"¡" } },
				{ { u"2", u"@" }, { u"á", u"Á" }, { u"?", u"¿" } },
				{ { u"3", u"#" }, { u"â", u"Â" }, { u"#", u"~" } },
				{ { u"4", u"$" }, { u"ã", u"Ã" }, { u"$", u"„" } },
				{ { u"5", u"%" }, { u"ä", u"Ä" }, { u"%", u"´" } },
				{ { u"6", u"^" }, { u"å", u"Å" }, { u"&", u"‘" } },
				{ { u"7", u"&" }, { u"æ", u"Æ" }, { u"'", u"’" } },
				{ { u"8", u"*" }, { u"ç", u"Ç" }, { u"(", u"‚" } },
				{ { u"9", u"(" }, { u"[", u"<" }, { u")", u"“" } },
				{ { u"0", u")" }, { u"]", u">" }, { u"*", u"”" } },
			},
			{
				{ { u"q", u"Q" }, { u"è", u"È" }, { u"/", u"¤" } },
				{ { u"w", u"W" }, { u"é", u"É" }, { u"\\", u"¢" } },
				{ { u"e", u"E" }, { u"ê", u"Ê" }, { u"[", u"€" } },
				{ { u"r", u"R" }, { u"ë", u"Ë" }, { u"]", u"£" } },
				{ { u"t", u"T" }, { u"ì", u"Ì" }, { u"^", u"¥" } },
				{ { u"y", u"Y" }, { u"í", u"Í" }, { u"_", u"§" } },
				{ { u"u", u"U" }, { u"î", u"Î" }, { u"`", u"¦" } },
				{ { u"i", u"I" }, { u"ï", u"Ï" }, { u"{", u"µ" } },
				{ { u"o", u"O" }, { u";", u"=" }, { u"}", u"" } },
				{ { u"p", u"P" }, { u":", u"+" }, { u"|", u"" } },
			},
			{
				{ { u"a", u"A" }, { u"ñ", u"Ñ" }, { u"@", u"" } },
				{ { u"s", u"S" }, { u"ò", u"Ò" }, { u"°", u"" } },
				{ { u"d", u"D" }, { u"ó", u"Ó" }, { u"‹", u"" } },
				{ { u"f", u"F" }, { u"ô", u"Ô" }, { u"›", u"" } },
				{ { u"g", u"G" }, { u"õ", u"Õ" }, { u"«", u"" } },
				{ { u"h", u"H" }, { u"ö", u"Ö" }, { u"»", u"" } },
				{ { u"j", u"J" }, { u"ø", u"Ø" }, { u"ª", u"" } },
				{ { u"k", u"K" }, { u"œ", u"Œ" }, { u"º", u"" } },
				{ { u"l", u"L" }, { u"`", u"~" }, { u"×", u"" } },
				{ { u"'", u"\"" }, { u"¡", u"\"" }, { u"÷", u"" } },
			},
			{
				{ { u"z", u"Z" }, { u"ß", u"ß" }, { u"+", u"" } },
				{ { u"x", u"X" }, { u"ù", u"Ù" }, { u",", u"" } },
				{ { u"c", u"C" }, { u"ú", u"Ú" }, { u"-", u"" } },
				{ { u"v", u"V" }, { u"û", u"Û" }, { u".", u"" } },
				{ { u"b", u"B" }, { u"ü", u"Ü" }, { u"\"", u"" } },
				{ { u"n", u"N" }, { u"ý", u"Ý" }, { u":", u"" } },
				{ { u"m", u"M" }, { u"ÿ", u"Ÿ" }, { u";", u"" } },
				{ { u",", u"-" }, { u",", u"-" }, { u"<", u"" } },
				{ { u".", u"_" }, { u".", u"_" }, { u"=", u"" } },
				{ { u"?", u"/" }, { u"¿", u"/" }, { u">", u"" } },
			},
		};

		// Colors of the native OSK
		const QColor osk_frame{ 51, 51, 51 };
		const QColor osk_key_back{ 179, 179, 179 };
		const QColor osk_special_back{ 51, 179, 179 };   // Space, backspace
		const QColor osk_special2_back{ 212, 207, 145 }; // Shift, layer, return
		const QColor osk_key_text{ 0, 0, 0 };
	}

	osk_page::osk_page(window& win, text_input_options options)
		: page(win)
		, m_options(std::move(options))
		, m_text(m_options.text)
		, m_caret(static_cast<int>(m_text.size()))
	{
	}

	osk_page::control osk_page::control_at(int col) const
	{
		switch (col / 2)
		{
		case 0: return control::shift;
		case 1: return control::layer;
		case 2: return control::space;
		case 3: return control::backspace;
		case 4: return control::enter;
		default: return control::none;
		}
	}

	QString osk_page::key_text(int row, int col) const
	{
		if (row < 0 || row >= rows - 1 || col < 0 || col >= columns)
		{
			return {};
		}

		const osk_key& key = s_osk_keys[row][col][m_layer];
		const char16_t* text = m_shift ? key.shifted : key.normal;
		return QString::fromUtf16(text);
	}

	void osk_page::insert(const QString& text)
	{
		if (text.isEmpty())
		{
			return;
		}

		if (m_text.size() + text.size() > m_options.max_length)
		{
			play_ui_sound(ui_sound::error);
			return;
		}

		m_text.insert(m_caret, text);
		m_caret += static_cast<int>(text.size());
		m_error.clear();
	}

	void osk_page::backspace()
	{
		if (m_caret > 0)
		{
			m_text.remove(m_caret - 1, 1);
			m_caret--;
			m_error.clear();
		}
	}

	void osk_page::finish()
	{
		if (m_done)
		{
			return;
		}

		if (m_options.validate)
		{
			if (const QString error = m_options.validate(m_text); !error.isEmpty())
			{
				m_error = error;
				play_ui_sound(ui_sound::error);
				return;
			}
		}

		m_done = true;
		play_ui_sound(ui_sound::osk_accept);

		const auto accepted = m_options.accepted;
		const QString text = m_text;
		m_window.pop_page();

		if (accepted)
		{
			accepted(text);
		}

		m_window.refresh_current_page();
	}

	void osk_page::cancel()
	{
		if (m_done)
		{
			return;
		}

		m_done = true;
		play_ui_sound(ui_sound::osk_cancel);

		const auto canceled = m_options.canceled;
		m_window.pop_page();

		if (canceled)
		{
			canceled();
		}
	}

	void osk_page::press_key()
	{
		if (m_row < rows - 1)
		{
			insert(key_text(m_row, m_col));
			return;
		}

		switch (control_at(m_col))
		{
		case control::shift: m_shift ^= 1; break;
		case control::layer: m_layer = (m_layer + 1) % 3; break;
		case control::space: insert(QStringLiteral(" ")); break;
		case control::backspace: backspace(); break;
		case control::enter: finish(); break;
		case control::none: break;
		}
	}

	void osk_page::on_button(button btn, bool is_repeat)
	{
		// Holding L2/R2 must not keep switching the layers
		if (is_repeat && (btn == button::l2 || btn == button::r2))
		{
			return;
		}

		const auto move_to = [this](int row, int col)
		{
			row = std::clamp(row, 0, rows - 1);
			col = (col + columns) % columns;

			if (row != m_row || col != m_col)
			{
				m_row = row;
				m_col = col;
				play_ui_sound(ui_sound::cursor);
			}
		};

		switch (btn)
		{
		case button::up: move_to(m_row - 1, m_row == rows - 1 ? m_col / 2 * 2 : m_col); break;
		case button::down: move_to(m_row + 1, m_col); break;
		case button::left: move_to(m_row, m_row == rows - 1 ? (m_col / 2 * 2) - 2 : m_col - 1); break;
		case button::right: move_to(m_row, m_row == rows - 1 ? (m_col / 2 * 2) + 2 : m_col + 1); break;
		case button::confirm:
			play_ui_sound(ui_sound::osk_accept);
			press_key();
			break;
		case button::cancel: cancel(); break;
		case button::start: finish(); break;
		case button::select: m_shift ^= 1; break;
		case button::triangle: insert(QStringLiteral(" ")); break;
		case button::square: backspace(); break;
		case button::l1: m_caret = std::max(0, m_caret - 1); break;
		case button::r1: m_caret = std::min(static_cast<int>(m_text.size()), m_caret + 1); break;
		case button::l2: m_layer = (m_layer + 2) % 3; break;
		case button::r2: m_layer = (m_layer + 1) % 3; break;
		default: break;
		}
	}

	bool osk_page::on_key(QKeyEvent* event)
	{
		switch (event->key())
		{
		case Qt::Key_Return:
		case Qt::Key_Enter:
			finish();
			return true;
		case Qt::Key_Escape:
			cancel();
			return true;
		case Qt::Key_Backspace:
			backspace();
			return true;
		case Qt::Key_Delete:
			if (m_caret < m_text.size()) m_text.remove(m_caret, 1);
			return true;
		case Qt::Key_Home:
			m_caret = 0;
			return true;
		case Qt::Key_End:
			m_caret = static_cast<int>(m_text.size());
			return true;
		case Qt::Key_Left:
			if (event->modifiers() == Qt::NoModifier && !m_text.isEmpty() && get_glyph_set() == glyph_set::keyboard)
			{
				m_caret = std::max(0, m_caret - 1);
				return true;
			}
			return false;
		case Qt::Key_Right:
			if (event->modifiers() == Qt::NoModifier && !m_text.isEmpty() && get_glyph_set() == glyph_set::keyboard)
			{
				m_caret = std::min(static_cast<int>(m_text.size()), m_caret + 1);
				return true;
			}
			return false;
		case Qt::Key_Up:
		case Qt::Key_Down:
		case Qt::Key_F1:
		case Qt::Key_F2:
			return false;
		default:
			break;
		}

		const QString text = event->text();

		if (!text.isEmpty() && text.at(0).isPrint())
		{
			insert(text);
			return true;
		}

		return false;
	}

	std::vector<hint> osk_page::hints() const
	{
		// The control hints are part of the keyboard itself
		return {};
	}

	void osk_page::update(double dt)
	{
		m_time += dt;
		m_anim = approach(m_anim, 1.0, dt, 12.0);
	}

	void osk_page::paint(QPainter& p, const QSizeF& size)
	{
		const qreal t = ease_out_cubic(m_anim);

		p.save();
		p.setRenderHint(QPainter::Antialiasing, false);

		// Dimmed background
		p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, static_cast<int>(204 * t)));
		p.setOpacity(p.opacity() * t);

		const qreal cell_w = 104.0;
		const qreal cell_h = 68.0;
		const qreal panel_w = columns * cell_w;
		const qreal panel_h = rows * cell_h;
		const qreal title_h = 48.0;
		const qreal preview_h = 84.0;
		const qreal button_h = 56.0;
		const qreal x0 = (size.width() - panel_w) / 2.0;

		// The message of the dialog above the input field
		const QFont desc_font = make_font(21);
		const qreal desc_h = m_options.description.isEmpty() ? 0.0
			: QFontMetricsF(desc_font).boundingRect(QRectF(0, 0, panel_w, 400), Qt::TextWordWrap, m_options.description).height() + 18;

		const qreal total_h = desc_h + title_h + preview_h + 24 + panel_h + 20 + button_h + (m_error.isEmpty() ? 0 : 40);
		qreal y = std::max(90.0, (size.height() - metrics::bottom_bar_height - total_h) / 2.0);

		if (desc_h > 0.0)
		{
			p.setRenderHint(QPainter::Antialiasing, true);
			p.setFont(desc_font);
			p.setPen(QColor(225, 225, 225));
			p.drawText(QRectF(x0, y, panel_w, desc_h - 18), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_options.description);
			y += desc_h;
		}

		// Input frame: title and preview
		const QRectF input_frame(x0, y, panel_w, title_h + preview_h);
		p.fillRect(input_frame, osk_frame);
		p.fillRect(QRectF(x0, y, panel_w, title_h), osk_frame.darker(130));

		p.setRenderHint(QPainter::Antialiasing, true);
		p.setPen(colors::text);
		p.setFont(make_font(24, QFont::DemiBold));
		p.drawText(QRectF(x0 + 22, y, panel_w - 44, title_h), Qt::AlignLeft | Qt::AlignVCenter, m_options.title);

		const QRectF preview(x0 + 22, y + title_h, panel_w - 44, preview_h);
		const QFont preview_font = make_font(30);
		p.setFont(preview_font);

		const QString shown = m_options.password ? QString(m_text.size(), QChar(0x2022)) : m_text;
		const QString before_caret = shown.left(m_caret);
		const qreal caret_x_raw = text_width(p, preview_font, before_caret);
		const qreal shift_x = std::max(0.0, caret_x_raw - (preview.width() - 20));

		p.save();
		p.setClipRect(preview);
		p.setPen(colors::text);
		p.drawText(QRectF(preview.left() - shift_x, preview.top(), 100000, preview.height()), Qt::AlignLeft | Qt::AlignVCenter, shown);

		if (std::fmod(m_time, 1.0) < 0.6)
		{
			p.fillRect(QRectF(preview.left() - shift_x + caret_x_raw + 1, preview.center().y() - 18, 2.5, 36), colors::text);
		}
		p.restore();

		y += title_h + preview_h + 24;

		// Key panel
		const QRectF panel(x0, y, panel_w, panel_h);
		p.setRenderHint(QPainter::Antialiasing, false);
		p.fillRect(panel.adjusted(-2, -2, 2, 2), osk_frame);

		const QFont key_font = make_font(28);
		const QFont control_font = make_font(21, QFont::DemiBold);

		// The selected key pulses
		const qreal pulse = 0.5 + 0.5 * std::sin(m_time * 5.0);

		const auto draw_cell = [&](const QRectF& rect, const QColor& back, const QString& text, const QFont& font, bool selected)
		{
			QColor color = back;

			if (selected)
			{
				color = QColor::fromRgbF(
					static_cast<float>(std::min(1.0, back.redF() + 0.25 * pulse)),
					static_cast<float>(std::min(1.0, back.greenF() + 0.25 * pulse)),
					static_cast<float>(std::min(1.0, back.blueF() + 0.25 * pulse)));
			}

			p.fillRect(rect.adjusted(1, 1, -1, -1), color);

			if (selected)
			{
				p.setPen(QPen(colors::purple, 3.0));
				p.setBrush(Qt::NoBrush);
				p.drawRect(rect.adjusted(2.5, 2.5, -2.5, -2.5));
			}

			p.setPen(osk_key_text);
			p.setFont(font);
			p.drawText(rect, Qt::AlignCenter, text);
		};

		for (int row = 0; row < rows - 1; row++)
		{
			for (int col = 0; col < columns; col++)
			{
				const QRectF rect(x0 + col * cell_w, y + row * cell_h, cell_w, cell_h);
				draw_cell(rect, osk_key_back, key_text(row, col), key_font, row == m_row && col == m_col);
			}
		}

		static const char16_t* layer_names[3] = { u"ÖÑß", u"@#:", u"ABC" };
		static const char16_t* shift_names[3] = { u"A/a", u"À/à", u"!/¡" };

		for (int i = 0; i < 5; i++)
		{
			const QRectF rect(x0 + i * 2 * cell_w, y + (rows - 1) * cell_h, cell_w * 2, cell_h);
			const bool selected = m_row == rows - 1 && m_col / 2 == i;

			switch (static_cast<control>(i + 1))
			{
			case control::shift: draw_cell(rect, osk_special2_back, QString::fromUtf16(shift_names[m_layer]), control_font, selected); break;
			case control::layer: draw_cell(rect, osk_special2_back, QString::fromUtf16(layer_names[m_layer]), control_font, selected); break;
			case control::space: draw_cell(rect, osk_special_back, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_SPACE)), control_font, selected); break;
			case control::backspace: draw_cell(rect, osk_special_back, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_BACKSPACE)), control_font, selected); break;
			case control::enter: draw_cell(rect, osk_special2_back, QCoreApplication::translate("bpm", "Return"), control_font, selected); break;
			case control::none: break;
			}
		}

		y += panel_h + 20;

		// Error of the validation
		if (!m_error.isEmpty())
		{
			p.setRenderHint(QPainter::Antialiasing, true);
			p.setFont(make_font(21, QFont::DemiBold));
			p.setPen(colors::guarana);
			p.drawText(QRectF(x0, y, panel_w, 32), Qt::AlignLeft | Qt::AlignVCenter, m_error);
			y += 40;
		}

		// Control hints below the panel, like the native OSK
		p.setRenderHint(QPainter::Antialiasing, true);
		const QFont hint_font = make_font(21);
		qreal hx = x0;

		const auto hint_button = [&](button btn, const QString& text)
		{
			const qreal glyph = 32.0;
			const qreal gw = button_glyph_width(btn, glyph);
			draw_button_glyph(p, btn, QPointF(hx + gw / 2, y + button_h / 2), glyph);
			p.setFont(hint_font);
			p.setPen(colors::text);
			const qreal tw = text_width(p, hint_font, text);
			p.drawText(QRectF(hx + gw + 10, y, tw + 4, button_h), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, text);
			hx += gw + 10 + tw + 36;
		};

		hint_button(button::cancel, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_CANCEL)));
		hint_button(button::triangle, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_SPACE)));
		hint_button(button::square, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_BACKSPACE)));
		hint_button(button::select, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_SHIFT)));
		hint_button(button::start, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_ACCEPT)));

		p.restore();
	}
}
