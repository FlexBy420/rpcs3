#include "stdafx.h"
#include "bpm_main_page.h"
#include "bpm_home_page.h"
#include "bpm_library_page.h"
#include "bpm_screenshots_page.h"
#include "bpm_trophies_page.h"
#include "bpm_window.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QPainter>

#include <algorithm>

namespace bpm
{
	static QString tr_bpm(const char* text)
	{
		return QCoreApplication::translate("bpm", text);
	}

	static constexpr qreal tabs_y = 18.0;
	static constexpr qreal tabs_h = 48.0;

	main_page::main_page(window& win)
		: page(win)
	{
		m_tabs[tab_recent] = std::make_unique<home_page>(win);
		m_tabs[tab_library] = std::make_unique<library_page>(win);
		m_tabs[tab_trophies] = std::make_unique<trophies_page>(win);
		m_tabs[tab_screenshots] = std::make_unique<screenshots_page>(win);
	}

	void main_page::open_search(const QString& initial_text)
	{
		m_window.ask_text({
			.title = QCoreApplication::translate("bpm", "Search"),
			.description = QCoreApplication::translate("bpm", "Search the library by title or serial (e.g. BLES01750)."),
			.text = initial_text,
			.max_length = 64,
			.accepted = [this](const QString& text)
			{
				const QString query = text.trimmed();
				m_search_focused = false;

				if (!query.isEmpty())
				{
					m_window.push_page(std::make_unique<search_page>(m_window, query));
				}
			},
		});
	}

	bool main_page::on_key(QKeyEvent* event)
	{
		if ((event->key() == Qt::Key_F && event->modifiers().testFlag(Qt::ControlModifier)) || event->key() == Qt::Key_Slash)
		{
			play_ui_sound(ui_sound::accept);
			open_search();
			return true;
		}

		return current().on_key(event);
	}

	void main_page::set_tab(int tab)
	{
		tab = std::clamp(tab, 0, static_cast<int>(tab_count) - 1);

		if (tab == m_tab)
		{
			return;
		}

		m_tabs[m_tab]->on_leave();
		m_tab = tab;
		m_tab_anim = 0.0;
		m_tabs[m_tab]->on_enter();
	}

	void main_page::on_enter()
	{
		current().on_enter();
	}

	void main_page::on_leave()
	{
		current().on_leave();
	}

	void main_page::update(double dt)
	{
		m_tab_anim = approach(m_tab_anim, 1.0, dt, 10.0);
		m_search_focus = approach(m_search_focus, m_search_focused ? 1.0 : 0.0, dt, 18.0);
		current().update(dt);
	}

	void main_page::on_button(button btn, bool is_repeat)
	{
		if ((btn == button::l1 || btn == button::r1) && !is_repeat)
		{
			set_tab((m_tab + (btn == button::r1 ? 1 : tab_count - 1)) % tab_count);
			play_ui_sound(ui_sound::cursor);
			return;
		}

		if (m_search_focused)
		{
			switch (btn)
			{
			case button::down:
			case button::cancel:
				m_search_focused = false;
				play_ui_sound(ui_sound::cursor);
				break;
			case button::confirm:
				if (!is_repeat)
				{
					play_ui_sound(ui_sound::accept);
					open_search();
				}
				break;
			default:
				break;
			}
			return;
		}

		if (btn == button::up && !is_repeat && current().at_top())
		{
			m_search_focused = true;
			play_ui_sound(ui_sound::cursor);
			return;
		}

		current().on_button(btn, is_repeat);
	}

	std::vector<hint> main_page::hints() const
	{
		if (m_search_focused)
		{
			return { { button::confirm, QCoreApplication::translate("bpm", "Search") }, { button::cancel, QCoreApplication::translate("bpm", "Back") } };
		}

		return current().hints();
	}

	QPixmap main_page::backdrop() const
	{
		return current().backdrop();
	}

	qreal main_page::backdrop_dim() const
	{
		return current().backdrop_dim();
	}

	game_ptr main_page::focused_game() const
	{
		if (m_search_focused)
		{
			return nullptr;
		}

		return current().focused_game();
	}

	void main_page::on_library_changed()
	{
		for (const auto& tab : m_tabs)
		{
			tab->on_library_changed();
		}
	}

	void main_page::on_language_changed()
	{
		for (const auto& tab : m_tabs)
		{
			tab->on_language_changed();
		}
	}

	void main_page::paint(QPainter& p, const QSizeF& size)
	{
		const qreal t = ease_out_cubic(m_tab_anim);

		p.save();
		p.setOpacity(p.opacity() * t);
		p.translate(0, 24.0 * (1.0 - t));
		current().paint(p, size);
		p.restore();

		paint_tab_bar(p, size);
	}

	void main_page::paint_tab_bar(QPainter& p, const QSizeF& size)
	{
		static const char* names[tab_count] =
		{
			QT_TRANSLATE_NOOP("bpm", "Recent"),
			QT_TRANSLATE_NOOP("bpm", "Library"),
			QT_TRANSLATE_NOOP("bpm", "Trophies"),
			QT_TRANSLATE_NOOP("bpm", "Screenshots"),
		};

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		const QFont tab_font = make_font(22, QFont::Bold, 1.5);
		p.setFont(tab_font);

		std::array<qreal, tab_count> widths{};
		qreal total = 0.0;

		for (int i = 0; i < tab_count; i++)
		{
			widths[i] = text_width(p, tab_font, tr_bpm(names[i]).toUpper()) + 56;
			total += widths[i] + 8;
		}

		total -= 8;

		const qreal glyph = 36.0;
		const qreal l1_w = button_glyph_width(button::l1, glyph);
		const qreal r1_w = button_glyph_width(button::r1, glyph);
		const qreal x0 = (size.width() - total) / 2.0;

		draw_panel(p, QRectF(x0 - l1_w - 34, tabs_y - 6, total + l1_w + r1_w + 68, tabs_h + 12), (tabs_h + 12) / 2, 190);
		paint_search_bar(p, x0 - l1_w - 34);

		draw_button_glyph(p, button::l1, QPointF(x0 - 18 - l1_w / 2, tabs_y + tabs_h / 2), glyph);
		draw_button_glyph(p, button::r1, QPointF(x0 + total + 18 + r1_w / 2, tabs_y + tabs_h / 2), glyph);

		// Sliding highlight
		qreal hx = x0;
		for (int i = 0; i < m_tab; i++) hx += widths[i] + 8;

		if (m_highlight_x < 0.0)
		{
			m_highlight_x = hx;
			m_highlight_w = widths[m_tab];
		}

		m_highlight_x = approach(m_highlight_x, hx, 1.0 / 60.0, 18.0);
		m_highlight_w = approach(m_highlight_w, widths[m_tab], 1.0 / 60.0, 18.0);

		p.setPen(Qt::NoPen);
		p.setBrush(colors::purple);
		p.drawRoundedRect(QRectF(m_highlight_x, tabs_y, m_highlight_w, tabs_h), tabs_h / 2, tabs_h / 2);

		qreal x = x0;
		for (int i = 0; i < tab_count; i++)
		{
			p.setPen(i == m_tab ? colors::focus_text : colors::text);
			p.drawText(QRectF(x, tabs_y, widths[i], tabs_h), Qt::AlignCenter | Qt::TextDontClip, tr_bpm(names[i]).toUpper());
			x += widths[i] + 8;
		}

		p.restore();
	}

	void main_page::paint_search_bar(QPainter& p, qreal tabs_left)
	{
		qreal left = metrics::margin;

		if (const QImage& logo = m_window.logo(); !logo.isNull())
		{
			left += metrics::logo_height * logo.width() / logo.height() + 32;
		}

		const qreal right = tabs_left - 32;

		if (right - left < tabs_h)
		{
			return;
		}

		const qreal focus = ease_out_cubic(m_search_focus);
		const qreal full_w = std::min(right - left, 360.0);
		const QRectF rect(left, tabs_y, tabs_h + (full_w - tabs_h) * focus, tabs_h);
		const qreal radius = rect.height() / 2;

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0x19, 0x1F, 0x36, static_cast<int>(190 + 50 * focus)));
		p.drawRoundedRect(rect, radius, radius);

		if (focus > 0.0)
		{
			QColor ring = colors::focus;
			ring.setAlphaF(static_cast<float>(focus));
			p.setPen(QPen(ring, 3.0));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(rect.adjusted(-1.5, -1.5, 1.5, 1.5), radius + 1.5, radius + 1.5);
		}

		const QColor icon_color = focus > 0.5 ? colors::text : colors::text_dim;
		const QPointF c(rect.left() + tabs_h / 2 - 3, rect.center().y() - 3);
		QPen pen(icon_color, 3.0);
		pen.setCapStyle(Qt::RoundCap);
		p.setPen(pen);
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(c, 9, 9);
		p.drawLine(c + QPointF(7, 7), c + QPointF(13, 13));

		if (focus > 0.05)
		{
			const QFont font = make_font(20);
			const QRectF text_rect = rect.adjusted(tabs_h + 6, 0, -20, 0);
			p.setClipRect(rect, Qt::IntersectClip);
			p.setOpacity(p.opacity() * focus);
			p.setFont(font);
			p.setPen(colors::text);
			p.drawText(text_rect, Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, font, QCoreApplication::translate("bpm", "Search"), std::max(0.0, text_rect.width())));
		}
		p.restore();
	}
}
