#include "stdafx.h"
#include "bpm_list_page.h"
#include "bpm_dialog.h"
#include "bpm_window.h"

#include <QCoreApplication>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>

#include <algorithm>

namespace bpm
{
	static const QColor page_back{ 0x11, 0x15, 0x25 };
	static const QColor sidebar_back{ 0x19, 0x1F, 0x36 };
	static const QColor row_back{ 0x1C, 0x23, 0x40 };
	static const QColor row_focus_back{ 0x2A, 0x33, 0x60 };
	static const QColor control_back{ 0x2E, 0x36, 0x66 };

	static constexpr qreal sidebar_width = 430.0;
	static constexpr qreal row_height = 72.0;
	static constexpr qreal row_gap = 8.0;
	static constexpr qreal header_height = 70.0;
	static constexpr qreal content_top = 190.0;

	list_page::list_page(window& win, tr_text title, tr_text subtitle, game_ptr game)
		: page(win)
		, m_title(std::move(title))
		, m_subtitle(std::move(subtitle))
		, m_game(std::move(game))
	{
	}

	void list_page::set_items(std::vector<list_item> items)
	{
		m_items = std::move(items);
		m_selected = 0;

		while (m_selected < m_items.size() && m_items[m_selected].is_header)
		{
			m_selected++;
		}

		if (m_selected >= m_items.size())
		{
			m_selected = 0;
		}

		m_highlight_y = -1.0;
	}

	void list_page::set_builder(std::function<std::vector<list_item>()> builder)
	{
		m_builder = std::move(builder);
		set_items(m_builder());
	}

	void list_page::set_sidebar(std::vector<sidebar_section> sections)
	{
		m_sections = std::move(sections);
		m_sidebar_focus = true;
		m_section = 0;

		// Start on the first real section
		while (m_section < m_sections.size() && !m_sections[m_section].builder)
		{
			m_section++;
		}

		if (m_section >= m_sections.size())
		{
			m_section = 0;
		}

		select_section(m_section);
	}

	void list_page::select_section(usz index)
	{
		if (index >= m_sections.size())
		{
			return;
		}

		m_section = index;

		if (m_sections[index].builder)
		{
			m_builder = m_sections[index].builder;
			set_items(m_builder());
		}
		else
		{
			m_builder = nullptr;
			set_items({});
		}

		m_scroll = m_scroll_target = 0.0;
	}

	void list_page::rebuild()
	{
		if (!m_builder)
		{
			return;
		}

		const usz selected = m_selected;
		m_items = m_builder();
		m_selected = std::min(selected, m_items.empty() ? 0 : m_items.size() - 1);

		// Don't land on a header
		while (m_selected < m_items.size() && m_items[m_selected].is_header)
		{
			m_selected++;
		}

		if (m_selected >= m_items.size())
		{
			m_selected = 0;
		}
	}

	void list_page::add_button(button btn, tr_text text, std::function<void()> action)
	{
		m_buttons.push_back({ btn, std::move(text), std::move(action) });
	}

	void list_page::on_enter()
	{
		rebuild();
	}

	void list_page::on_leave()
	{
		if (!std::exchange(m_closed, true) && m_on_close)
		{
			m_on_close();
		}
	}

	QPixmap list_page::backdrop() const
	{
		// The page has its own solid background
		return {};
	}

	void list_page::move(int delta)
	{
		if (m_items.empty())
		{
			return;
		}

		s64 index = static_cast<s64>(m_selected);
		s64 last_valid = index;
		const s64 steps = std::abs(delta);
		const s64 dir = delta > 0 ? 1 : -1;

		for (s64 i = 0; i < steps; i++)
		{
			do
			{
				index += dir;
			}
			while (index >= 0 && index < static_cast<s64>(m_items.size()) && m_items[index].is_header);

			if (index < 0 || index >= static_cast<s64>(m_items.size()))
			{
				break;
			}

			last_valid = index;
		}

		if (static_cast<usz>(last_valid) != m_selected)
		{
			m_selected = static_cast<usz>(last_valid);
			play_ui_sound(ui_sound::cursor);
		}
	}

	void list_page::open_choices(list_item& item)
	{
		const std::vector<QString> choices = item.choices();

		if (choices.empty())
		{
			return;
		}

		m_window.push_page(std::make_unique<choice_dialog>(m_window, item.label, choices, item.chosen ? item.chosen() : 0, item.choose));
	}

	void list_page::go_back()
	{
		if (m_on_back && !m_on_back())
		{
			return;
		}

		m_window.pop_page();
	}

	void list_page::on_button(button btn, bool /*is_repeat*/)
	{
		const bool has_sidebar = !m_sections.empty();
		const bool has_items = std::any_of(m_items.cbegin(), m_items.cend(), [](const list_item& i) { return !i.is_header; });

		if (has_sidebar && m_sidebar_focus)
		{
			// Sidebar navigation
			switch (btn)
			{
			case button::up:
			case button::down:
			{
				const usz before = m_section;
				if (btn == button::up && m_section > 0) select_section(m_section - 1);
				if (btn == button::down && m_section + 1 < m_sections.size()) select_section(m_section + 1);
				if (before != m_section) play_ui_sound(ui_sound::cursor);
				return;
			}
			case button::confirm:
			case button::right:
				if (m_sections[m_section].activate)
				{
					play_ui_sound(ui_sound::accept);
					m_sections[m_section].activate();
				}
				else if (has_items)
				{
					m_sidebar_focus = false;
					m_highlight_y = -1.0;
					play_ui_sound(ui_sound::cursor);
				}
				return;
			case button::cancel:
				go_back();
				return;
			default:
				break;
			}
		}
		else
		{
			list_item* item = m_selected < m_items.size() ? &m_items[m_selected] : nullptr;
			const bool enabled = item && is_enabled(*item);

			switch (btn)
			{
			case button::up: move(-1); return;
			case button::down: move(1); return;
			case button::l1: move(-8); return;
			case button::r1: move(8); return;
			case button::l2:
			case button::r2:
				// Numbers change in bigger steps
				if (enabled && item->change_coarse)
				{
					item->change_coarse(btn == button::r2 ? 1 : -1);
					play_ui_sound(ui_sound::cursor);
					return;
				}

				// Scroll the description of the focused row
				if (m_desc_max_scroll > 0.0)
				{
					m_desc_scroll_target = std::clamp(m_desc_scroll_target + (btn == button::r2 ? 90.0 : -90.0), 0.0, m_desc_max_scroll);

					// Manual scrolling pauses the automatic one for a while
					m_desc_auto_time = -4.0;
					return;
				}
				break;
			case button::left:
				if (enabled && item->change)
				{
					item->change(-1);
					play_ui_sound(ui_sound::cursor);
				}
				else if (has_sidebar)
				{
					// Back to the sections
					m_sidebar_focus = true;
					play_ui_sound(ui_sound::cursor);
				}
				return;
			case button::right:
				if (enabled && item->change)
				{
					item->change(1);
					play_ui_sound(ui_sound::cursor);
				}
				return;
			case button::confirm:
				if (enabled)
				{
					play_ui_sound(ui_sound::accept);

					if (item->choices && item->choose)
					{
						open_choices(*item);
					}
					else if (item->activate)
					{
						item->activate();
					}
					else if (item->change)
					{
						item->change(1);
					}
				}
				else if (item)
				{
					play_ui_sound(ui_sound::error);
				}
				return;
			case button::cancel:
				if (has_sidebar)
				{
					m_sidebar_focus = true;
					play_ui_sound(ui_sound::cancel);
				}
				else
				{
					go_back();
				}
				return;
			default:
				break;
			}
		}

		for (const extra_button& extra : m_buttons)
		{
			if (extra.btn == btn)
			{
				play_ui_sound(ui_sound::accept);
				extra.action();
				return;
			}
		}
	}

	std::vector<hint> list_page::hints() const
	{
		std::vector<hint> result;

		for (const extra_button& extra : m_buttons)
		{
			result.push_back({ extra.btn, extra.text.str() });
		}

		if (!m_sections.empty() && m_sidebar_focus)
		{
			result.push_back({ button::confirm, QCoreApplication::translate("bpm", "Select") });
			result.push_back({ button::cancel, QCoreApplication::translate("bpm", "Back") });
			return result;
		}

		if (m_selected < m_items.size())
		{
			const list_item& item = m_items[m_selected];

			if (m_desc_max_scroll > 0.0)
			{
				result.push_back({ button::r2, QCoreApplication::translate("bpm", "Scroll") });
			}

			if (is_enabled(item))
			{
				if (item.change && !item.checked)
				{
					result.push_back({ button::left, QCoreApplication::translate("bpm", "Change") });
				}

				if (item.change_coarse)
				{
					result.push_back({ button::r2, QCoreApplication::translate("bpm", "Bigger steps") });
				}

				if (item.activate || item.checked || item.choices)
				{
					result.push_back({ button::confirm, item.checked ? QCoreApplication::translate("bpm", "Toggle") : QCoreApplication::translate("bpm", "Select") });
				}
			}
		}

		result.push_back({ button::cancel, QCoreApplication::translate("bpm", "Back") });
		return result;
	}

	void list_page::update(double dt)
	{
		m_scroll = approach(m_scroll, m_scroll_target, dt, 14.0);

		// A new description starts at the top
		if (m_selected != m_desc_item)
		{
			m_desc_item = m_selected;
			m_desc_scroll = m_desc_scroll_target = 0.0;
			m_desc_auto_time = 0.0;
		}

		if (m_desc_max_scroll > 0.0)
		{
			constexpr double start_delay = 1.5;
			constexpr double end_delay = 2.5;
			constexpr double speed = 28.0; // Pixels per second

			m_desc_auto_time += dt;

			if (m_desc_auto_time >= 0.0)
			{
				const double scroll_time = m_desc_max_scroll / speed;
				const double t = m_desc_auto_time - start_delay;

				if (t < 0.0)
				{
					m_desc_scroll_target = 0.0;
				}
				else if (t < scroll_time)
				{
					m_desc_scroll_target = m_desc_scroll = t * speed;
				}
				else if (t < scroll_time + end_delay)
				{
					m_desc_scroll_target = m_desc_max_scroll;
				}
				else
				{
					m_desc_auto_time = 0.0;
					m_desc_scroll_target = 0.0;
				}
			}
		}

		m_desc_scroll = approach(m_desc_scroll, m_desc_scroll_target, dt, 16.0);
	}

	void list_page::paint(QPainter& p, const QSizeF& size)
	{
		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.fillRect(QRectF(QPointF(0, 0), size), page_back);

		qreal content_left = metrics::margin;

		if (!m_sections.empty())
		{
			paint_sidebar(p, size, sidebar_width);
			content_left = sidebar_width + 56;
		}

		const qreal content_right = size.width() - metrics::margin - m_right_reserve;

		// Title
		const QString title = !m_sections.empty() && m_section < m_sections.size() ? m_sections[m_section].name.str() : m_title.str();
		p.setPen(colors::text);
		p.setFont(make_font(40, QFont::Bold));
		p.drawText(QRectF(content_left, 96, content_right - content_left, 56), Qt::AlignLeft | Qt::AlignVCenter, title);

		const QString subtitle = !m_sections.empty() ? m_title.str() + (m_subtitle.empty() ? QString() : QStringLiteral("  |  ") + m_subtitle.str()) : m_subtitle.str();
		if (!subtitle.isEmpty())
		{
			p.setPen(colors::text_dim);
			p.setFont(make_font(20, QFont::DemiBold, 1.0));
			p.drawText(QRectF(content_left, 148, content_right - content_left, 30), Qt::AlignLeft | Qt::AlignVCenter, subtitle.toUpper());
		}

		paint_items(p, QRectF(content_left, content_top, content_right - content_left, size.height() - metrics::bottom_bar_height - 20 - content_top));

		p.restore();
	}

	void list_page::paint_sidebar(QPainter& p, const QSizeF& size, qreal width)
	{
		p.fillRect(QRectF(0, 0, width, size.height()), sidebar_back);

		const QFont font = make_font(26);
		qreal y = 96.0;

		std::vector<qreal> ys;
		for (const sidebar_section& section : m_sections)
		{
			if (section.separator_before)
			{
				y += 26;
			}
			ys.push_back(y);
			y += 64;
		}

		if (m_section_highlight_y < 0.0)
		{
			m_section_highlight_y = ys[m_section];
		}
		m_section_highlight_y = approach(m_section_highlight_y, ys[m_section], 1.0 / 60.0, 22.0);

		// Scroll the sections when they don't fit above the bottom bar
		const qreal top = 96.0;
		const qreal bottom = size.height() - metrics::bottom_bar_height - 20.0;
		const qreal max_scroll = std::max(0.0, y - 4.0 - bottom);
		qreal scroll_target = std::clamp(m_sidebar_scroll, 0.0, max_scroll);

		if (max_scroll > 0.0)
		{
			const qreal sel_top = ys[m_section] - 64.0;
			const qreal sel_bottom = ys[m_section] + 60.0 + 64.0;

			if (sel_top - scroll_target < top)
			{
				scroll_target = sel_top - top;
			}
			else if (sel_bottom - scroll_target > bottom)
			{
				scroll_target = sel_bottom - bottom;
			}

			scroll_target = std::clamp(scroll_target, 0.0, max_scroll);
		}

		m_sidebar_scroll = max_scroll > 0.0 ? approach(m_sidebar_scroll, scroll_target, 1.0 / 60.0, 18.0) : 0.0;

		p.save();
		p.setClipRect(QRectF(0, top - 10, width, bottom - top + 10), Qt::IntersectClip);
		p.translate(0, -m_sidebar_scroll);

		// Highlight of the selected section with a bright bar on the left
		{
			const QRectF rect(0, m_section_highlight_y, width, 60);
			QLinearGradient back(rect.topLeft(), rect.topRight());
			back.setColorAt(0.0, QColor(0x68, 0x6D, 0xE0, m_sidebar_focus ? 255 : 150));
			back.setColorAt(1.0, QColor(0x4E, 0x34, 0xC9, m_sidebar_focus ? 160 : 70));
			p.fillRect(rect, back);
			p.fillRect(QRectF(0, rect.top(), 5, rect.height()), colors::blueberry);
		}

		for (usz i = 0; i < m_sections.size(); i++)
		{
			const sidebar_section& section = m_sections[i];

			if (section.separator_before)
			{
				p.fillRect(QRectF(48, ys[i] - 15, width - 96, 1), QColor(255, 255, 255, 40));
			}

			const QRectF rect(0, ys[i], width, 60);
			qreal text_x = 48;

			if (!section.icon.isEmpty())
			{
				if (QImage icon = load_ui_image(QStringLiteral("home/256/") + section.icon); !icon.isNull())
				{
					icon = icon.scaled(QSize(56, 56), Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
					{
						QPainter tp(&icon);
						tp.setCompositionMode(QPainter::CompositionMode_SourceIn);
						tp.fillRect(icon.rect(), i == m_section ? colors::text : colors::text_dim);
					}
					const qreal h = 28.0;
					const qreal w = h * icon.width() / icon.height();
					p.drawImage(QRectF(text_x + (32 - w) / 2, rect.center().y() - h / 2, w, h), icon);
				}
				text_x += 52;
			}

			p.setFont(font);
			p.setPen(i == m_section ? colors::text : QColor(200, 205, 225));
			p.drawText(QRectF(text_x, rect.top(), width - text_x - 20, rect.height()), Qt::AlignLeft | Qt::AlignVCenter, section.name.str());
		}

		p.restore();
	}

	void list_page::paint_items(QPainter& p, const QRectF& area)
	{
		if (m_items.empty())
		{
			p.setFont(make_font(24));
			p.setPen(colors::text_dim);
			p.drawText(area.adjusted(0, 10, 0, 0), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_empty_text.str());
			return;
		}

		const bool focus_items = m_sections.empty() || !m_sidebar_focus;
		const qreal list_w = std::min(area.width(), 1500.0);
		const QFont label_font = make_font(25);
		const QFont value_font = make_font(23);
		const QFont header_font = make_font(26, QFont::Bold);
		const QFont desc_font = make_font(20);
		const QFontMetricsF desc_fm(desc_font);

		constexpr qreal max_desc_h = 220.0;

		if (m_desc_cache_width != list_w)
		{
			m_desc_cache.clear();
			m_desc_cache_width = list_w;
		}

		const auto full_desc_height = [&](usz i) -> qreal
		{
			const QString& text = m_items[i].description;

			if (m_items[i].is_header || text.isEmpty())
			{
				return 0.0;
			}

			const int indent = std::max(0, m_items[i].indent);
			const QString key = indent ? QString::number(indent) + QChar(0) + text : text;

			if (const auto it = m_desc_cache.find(key); it != m_desc_cache.end())
			{
				return it->second;
			}

			p.save();
			p.setFont(desc_font);
			const qreal h = p.boundingRect(QRectF(0, 0, list_w - 48 - indent * 56.0, 100000), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, text).height();
			p.restore();

			m_desc_cache.emplace(key, h);
			return h;
		};

		const qreal full_desc_h = m_selected < m_items.size() && focus_items ? full_desc_height(m_selected) : 0.0;

		m_desc_max_scroll = std::max(0.0, full_desc_h - max_desc_h);
		m_desc_scroll_target = std::clamp(m_desc_scroll_target, 0.0, m_desc_max_scroll);
		m_desc_scroll = std::clamp(m_desc_scroll, 0.0, m_desc_max_scroll);

		const auto desc_height = [&](usz i) -> qreal
		{
			const qreal h = full_desc_height(i);
			return h <= 0.0 ? 0.0 : std::min(max_desc_h, h) + 14;
		};

		std::vector<qreal> ys(m_items.size());
		qreal y = 0.0;
		for (usz i = 0; i < m_items.size(); i++)
		{
			ys[i] = y;
			y += m_items[i].is_header ? header_height : row_height + desc_height(i) + row_gap;
		}
		const qreal content_h = y;
		const qreal view_h = area.height();

		// Keep the selection in view
		const qreal sel_y = ys[m_selected];
		const qreal sel_h = row_height + desc_height(m_selected);
		qreal target = m_scroll_target;
		if (sel_y - target < view_h * 0.2) target = sel_y - view_h * 0.2;
		if (sel_y + sel_h - target > view_h * 0.85) target = sel_y + sel_h - view_h * 0.85;
		m_scroll_target = std::clamp(target, 0.0, std::max(0.0, content_h - view_h));

		if (m_highlight_y < 0.0)
		{
			m_scroll = m_scroll_target;
		}
		m_highlight_y = sel_y;

		p.save();
		p.setClipRect(area.adjusted(-12, -12, 12, 12));
		p.translate(area.left(), area.top() - m_scroll);

		for (usz i = 0; i < m_items.size(); i++)
		{
			const list_item& item = m_items[i];
			const qreal iy = ys[i];

			if (iy - m_scroll > view_h + 20 || iy - m_scroll + row_height + max_desc_h + 20 < -20)
			{
				continue;
			}

			if (item.is_header)
			{
				p.setFont(header_font);
				p.setPen(colors::text);
				p.drawText(QRectF(4, iy + 22, list_w, header_height - 22), Qt::AlignLeft | Qt::AlignVCenter, item.label);
				continue;
			}

			const bool focused = focus_items && i == m_selected;
			const bool enabled = is_enabled(item);
			const qreal extra = desc_height(i);
			const qreal indent = std::max(0, item.indent) * 56.0;
			const QRectF row(indent, iy, list_w - indent, row_height + extra);
			const QRectF line(indent, iy, list_w - indent, row_height);

			if (indent > 0.0)
			{
				const qreal gx = indent - 28.0;
				p.setPen(QPen(QColor(0x4A, 0x50, 0x70), 2.5, Qt::SolidLine, Qt::RoundCap));
				p.drawLine(QPointF(gx, iy - 8), QPointF(gx, line.center().y()));
				p.drawLine(QPointF(gx, line.center().y()), QPointF(indent - 8, line.center().y()));
			}

			// Row
			p.setPen(Qt::NoPen);
			p.setBrush(focused ? row_focus_back : row_back);
			p.drawRoundedRect(row, 6, 6);

			if (focused)
			{
				p.setBrush(Qt::NoBrush);
				p.setPen(QPen(colors::blueberry, 2.5));
				p.drawRoundedRect(row.adjusted(1, 1, -1, -1), 6, 6);
			}

			QColor fg = item.is_danger ? QColor(255, 120, 120) : colors::text;
			if (!enabled) fg.setAlpha(110);

			qreal right = line.right() - 24;
			qreal left = indent + 24;

			if (!item.icon.isNull())
			{
				// Keep the aspect ratio of wide pictures (e.g. savestate previews)
				const qreal icon_h = item.icon.width() > item.icon.height() * 1.2 ? 54.0 : 44.0;
				const qreal icon_w = std::min(icon_h * item.icon.width() / std::max(1, item.icon.height()), 110.0);
				p.drawImage(QRectF(left, line.center().y() - icon_h / 2, icon_w, icon_h), item.icon);
				left += icon_w + 16;
			}

			const qreal cy = line.center().y();

			if (item.opens_page)
			{
				QPen chevron(fg, 3.0);
				chevron.setCapStyle(Qt::RoundCap);
				chevron.setJoinStyle(Qt::RoundJoin);
				p.setPen(chevron);
				p.setBrush(Qt::NoBrush);
				p.drawPolyline(QPolygonF({ QPointF(right - 10, cy - 10), QPointF(right, cy), QPointF(right - 10, cy + 10) }));
				right -= 40;
			}

			if (item.checked)
			{
				// Toggle switch
				const bool on = item.checked();
				const QRectF track(right - 66, cy - 17, 66, 34);
				p.setPen(Qt::NoPen);
				QColor track_color = on ? colors::blueberry : QColor(0x4A, 0x50, 0x70);
				if (!enabled) track_color.setAlpha(110);
				p.setBrush(track_color);
				p.drawRoundedRect(track, 17, 17);
				p.setBrush(QColor(255, 255, 255, enabled ? 255 : 150));
				p.drawEllipse(QPointF(on ? track.right() - 17 : track.left() + 17, cy), 13, 13);
				right -= 66 + 24;

				// A value next to the switch
				if (item.value)
				{
					const QString value = item.value().trimmed();
					p.setFont(value_font);
					const qreal value_w = text_width(p, value_font, value);
					p.setPen(colors::text_dim);
					p.drawText(QRectF(right - value_w, line.top(), value_w + 4, line.height()), Qt::AlignRight | Qt::AlignVCenter | Qt::TextDontClip, value);
					right -= value_w + 30;
				}
			}
			else if (item.slider && item.value)
			{
				// Slider with the value next to it
				const QString value = item.value().trimmed();
				p.setFont(value_font);
				const qreal value_w = std::max(90.0, text_width(p, value_font, value));
				p.setPen(fg);
				p.drawText(QRectF(right - value_w, line.top(), value_w, line.height()), Qt::AlignRight | Qt::AlignVCenter | Qt::TextDontClip, value);
				right -= value_w + 24;

				const qreal track_w = std::min(480.0, list_w * 0.38);
				const qreal pos = std::clamp(item.slider(), 0.0, 1.0);
				const QRectF track(right - track_w, cy - 3, track_w, 6);
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(0x4A, 0x50, 0x70));
				p.drawRoundedRect(track, 3, 3);
				p.setBrush(enabled ? colors::blueberry : QColor(0x4A, 0x50, 0x70));
				p.drawRoundedRect(QRectF(track.left(), track.top(), track.width() * pos, track.height()), 3, 3);
				p.setBrush(QColor(255, 255, 255, enabled ? 255 : 150));
				p.drawEllipse(QPointF(track.left() + track.width() * pos, cy), 14, 14);
				right -= track_w + 30;
			}
			else if (item.value)
			{
				const QString value = item.value().trimmed();
				p.setFont(value_font);
				const QString elided = elide_text(p, value_font, value, list_w * 0.45, Qt::ElideMiddle);
				const qreal value_w = text_width(p, value_font, elided);

				if ((item.change || item.choices || item.activate) && !item.opens_page)
				{
					// Dropdown box
					const bool dropdown = item.change || item.choices;
					const QRectF box(right - value_w - (dropdown ? 70 : 40), cy - 25, value_w + (dropdown ? 70 : 40), 50);
					p.setPen(Qt::NoPen);
					QColor back = focused ? QColor(0x3A, 0x44, 0x80) : control_back;
					if (!enabled) back.setAlpha(110);
					p.setBrush(back);
					p.drawRoundedRect(box, 5, 5);

					p.setPen(fg);
					p.drawText(QRectF(box.left() + 20, box.top(), value_w + 4, box.height()), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, elided);

					if (dropdown)
					{
						p.setPen(Qt::NoPen);
						p.setBrush(fg);
						const qreal ax = box.right() - 26;
						p.drawPolygon(QPolygonF({ QPointF(ax - 8, cy - 4), QPointF(ax + 8, cy - 4), QPointF(ax, cy + 6) }));
					}

					right = box.left() - 24;
				}
				else
				{
					QColor value_color = colors::text_dim;
					if (!enabled) value_color.setAlpha(110);
					p.setPen(value_color);
					p.drawText(QRectF(right - value_w, line.top(), value_w + 4, line.height()), Qt::AlignRight | Qt::AlignVCenter | Qt::TextDontClip, elided);
					right -= value_w + 30;
				}
			}

			qreal label_w = std::max(0.0, right - left);

			if (!item.tag.isEmpty())
			{
				const QFont tag_font = make_font(15, QFont::Bold, 1.0);
				const QString tag = item.tag.toUpper();
				const qreal tag_w = text_width(p, tag_font, tag) + 20;
				label_w = std::max(0.0, label_w - tag_w - 16);

				p.setFont(label_font);
				const qreal tag_x = left + std::min(label_w, text_width(p, label_font, item.label)) + 16;
				const QRectF chip(tag_x, cy - 13, tag_w, 26);
				p.setPen(Qt::NoPen);
				p.setBrush(enabled ? colors::peach : QColor(0x4A, 0x50, 0x70));
				p.drawRoundedRect(chip, 13, 13);
				p.setFont(tag_font);
				p.setPen(colors::deepest_midnight);
				p.drawText(chip, Qt::AlignCenter | Qt::TextDontClip, tag);
			}

			p.setFont(label_font);
			p.setPen(fg);
			p.drawText(QRectF(left, line.top(), label_w, line.height()), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, label_font, item.label, label_w));

			// Description below the label
			if (extra > 0.0)
			{
				const QRectF desc_rect(indent + 24, line.bottom() - 6, list_w - indent - 48, extra - 8);
				const qreal scroll = focused ? m_desc_scroll : 0.0;

				QColor desc_color = focused ? QColor(185, 192, 215) : QColor(150, 157, 182);
				if (!enabled) desc_color.setAlpha(110);

				p.save();
				p.setClipRect(desc_rect, Qt::IntersectClip);
				p.setFont(desc_font);
				p.setPen(desc_color);
				p.drawText(QRectF(desc_rect.left(), desc_rect.top() - scroll, desc_rect.width(), full_desc_height(i) + 20), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, item.description);
				p.restore();

				// Scroll bar
				if (focused && m_desc_max_scroll > 0.0)
				{
					const qreal track_h = desc_rect.height();
					const qreal thumb_h = std::max(30.0, track_h * track_h / (track_h + m_desc_max_scroll));
					const qreal thumb_y = desc_rect.top() + (track_h - thumb_h) * (m_desc_scroll / m_desc_max_scroll);
					p.setPen(Qt::NoPen);
					p.setBrush(QColor(255, 255, 255, 40));
					p.drawRoundedRect(QRectF(list_w - 14, desc_rect.top(), 5, track_h), 2.5, 2.5);
					p.setBrush(colors::blueberry);
					p.drawRoundedRect(QRectF(list_w - 14, thumb_y, 5, thumb_h), 2.5, 2.5);
				}
			}
		}

		p.restore();
	}
}
