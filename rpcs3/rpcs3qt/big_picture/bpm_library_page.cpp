#include "stdafx.h"
#include "bpm_library_page.h"
#include "bpm_details_page.h"
#include "bpm_list_page.h"
#include "bpm_main_page.h"
#include "bpm_option_pages.h"
#include "bpm_window.h"

#include "rpcs3qt/gui_settings.h"

#include <QCoreApplication>
#include <QFontMetricsF>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace bpm
{
	static const QString collection_prefix = QStringLiteral("collection:");

	static constexpr qreal header_y = main_page::content_top + 4.0;
	static constexpr qreal header_h = 44.0;
	static constexpr qreal view_top = header_y + header_h + 30.0;

	static constexpr qreal xmb_focus_x = 486.0;
	static constexpr qreal xmb_focus_y = 405.0;
	static constexpr qreal xmb_focus_w = 320.0;
	static constexpr qreal xmb_focus_h = 176.0;
	static constexpr qreal xmb_item_w = 194.0;
	static constexpr qreal xmb_item_h = 106.0;
	static constexpr qreal xmb_next_first_y = xmb_focus_y + xmb_focus_h + 30.0;
	static constexpr qreal xmb_prev_last_y = 230.0;
	static constexpr qreal xmb_item_pitch = 130.0;

	static constexpr qreal list_row_h = 84.0;
	static constexpr qreal list_top = view_top - 16.0;

	static qreal lerp(qreal a, qreal b, qreal t)
	{
		return a + (b - a) * t;
	}

	library_page::library_page(window& win)
		: page(win)
		, m_grid(win)
	{
		const auto settings = m_window.get_gui_settings();
		m_sort = static_cast<sort_mode>(std::clamp(settings->GetValue(settings::library_sort).toInt(), 0, static_cast<int>(sort_mode::count) - 1));
		m_layout = static_cast<library_layout>(std::clamp(settings->GetValue(settings::library_layout).toInt(), 0, static_cast<int>(library_layout::count) - 1));

		if (const QString saved = settings->GetValue(settings::library_filter).toString(); !saved.isEmpty())
		{
			m_filter = saved;
		}

		if (m_filter == "disc" || m_filter == "digital" || m_filter == "classics")
		{
			m_filter = QStringLiteral("all");
		}

		const QStringList hidden_categories = settings->GetValue(settings::library_hidden_categories).toStringList();

		for (usz i = 0; i < m_categories.size(); i++)
		{
			m_categories[i] = !hidden_categories.contains(game_library::category_id(static_cast<game_category>(i)));
		}

		rebuild();
	}

	void library_page::on_enter()
	{
		m_info_anim = 0.0;
	}

	void library_page::on_library_changed()
	{
		m_layout = static_cast<library_layout>(std::clamp(m_window.get_gui_settings()->GetValue(settings::library_layout).toInt(), 0, static_cast<int>(library_layout::count) - 1));
		rebuild();
	}

	std::vector<game_ptr> library_page::filtered(const QString& id, bool apply_categories) const
	{
		const game_library& lib = m_window.library();
		std::vector<game_ptr> games = id == "hidden" ? lib.hidden() : lib.all();

		const auto keep = [&games](auto&& pred)
		{
			games.erase(std::remove_if(games.begin(), games.end(), [&](const game_ptr& g) { return !pred(g); }), games.end());
		};

		if (id == "recent") keep([](const game_ptr& g) { return g->last_played.isValid(); });
		else if (id == "savestates") keep([](const game_ptr& g) { return !g->savestate.empty(); });
		else if (id.startsWith(collection_prefix)) games = lib.collection_games(id.mid(collection_prefix.size()));

		if (apply_categories)
		{
			keep([this](const game_ptr& g) { return category_shown(g->category); });
		}

		return games;
	}

	void library_page::set_category_shown(game_category category, bool shown)
	{
		m_categories[static_cast<usz>(category)] = shown;

		QStringList hidden_categories;

		for (usz i = 0; i < m_categories.size(); i++)
		{
			if (!m_categories[i])
			{
				hidden_categories << game_library::category_id(static_cast<game_category>(i));
			}
		}

		m_window.get_gui_settings()->SetValue(settings::library_hidden_categories, hidden_categories);
		m_grid.set_games({});
		rebuild();
	}

	QString library_page::filter_name(const QString& id) const
	{
		if (id == "recent") return QCoreApplication::translate("bpm", "Recently Played");
		if (id == "savestates") return QCoreApplication::translate("bpm", "With Savestates");
		if (id == "hidden") return QCoreApplication::translate("bpm", "Hidden Games");
		if (id.startsWith(collection_prefix)) return id.mid(collection_prefix.size());
		return QCoreApplication::translate("screenshot_manager_dialog", "All Games");
	}

	std::vector<library_page::filter> library_page::filters() const
	{
		std::vector<filter> result;

		for (const char* id : { "all", "recent", "savestates", "hidden" })
		{
			const QString qid = QString::fromLatin1(id);
			result.push_back({ qid, filter_name(qid), filtered(qid).size(), false });
		}

		for (const QString& name : m_window.library().collections())
		{
			const QString qid = collection_prefix + name;
			result.push_back({ qid, name, filtered(qid).size(), true });
		}

		return result;
	}

	void library_page::set_filter(const QString& id)
	{
		m_filter = id;
		m_window.get_gui_settings()->SetValue(settings::library_filter, id);
		m_selected = 0;
		m_scroll = m_scroll_target = 0.0;
		m_grid.set_games({});
		rebuild();
	}

	void library_page::rebuild(bool keep_position)
	{
		// The collection may have been removed
		if (m_filter.startsWith(collection_prefix) && !m_window.library().collections().contains(m_filter.mid(collection_prefix.size())))
		{
			m_filter = QStringLiteral("all");
		}

		const game_ptr previous = focused_game();

		std::vector<game_ptr> games = filtered(m_filter);

		switch (m_sort)
		{
		case sort_mode::name:
		case sort_mode::count:
			break;
		case sort_mode::name_desc:
			std::reverse(games.begin(), games.end());
			break;
		case sort_mode::last_played:
			std::stable_sort(games.begin(), games.end(), [](const game_ptr& a, const game_ptr& b)
			{
				if (a->last_played.isValid() != b->last_played.isValid()) return a->last_played.isValid();
				return a->last_played.isValid() && a->last_played > b->last_played;
			});
			break;
		case sort_mode::playtime:
			std::stable_sort(games.begin(), games.end(), [](const game_ptr& a, const game_ptr& b) { return a->playtime_ms > b->playtime_ms; });
			break;
		}

		m_games = games;
		m_grid.set_games(std::move(games), keep_position);

		if (keep_position)
		{
			m_selected = m_games.empty() ? 0 : std::min(m_selected, m_games.size() - 1);
		}
		else
		{
			m_selected = 0;
			for (usz i = 0; previous && i < m_games.size(); i++)
			{
				if (m_games[i]->info->path == previous->info->path) m_selected = i;
			}
		}

		m_xmb_scroll = static_cast<qreal>(m_selected);
	}

	bool library_page::at_top() const
	{
		if (m_games.empty())
		{
			return true;
		}

		if (m_layout == library_layout::grid)
		{
			return m_grid.selected() < std::max<usz>(1, m_grid.columns());
		}

		return m_selected == 0;
	}

	game_ptr library_page::focused_game() const
	{
		if (m_layout == library_layout::grid)
		{
			return m_grid.selected_game();
		}

		return m_selected < m_games.size() ? m_games[m_selected] : nullptr;
	}

	QPixmap library_page::backdrop() const
	{
		if (m_selection_time < 0.4)
		{
			return {};
		}

		if (game_ptr game = focused_game())
		{
			return m_window.library().background(game);
		}

		return {};
	}

	qreal library_page::backdrop_dim() const
	{
		return m_layout == library_layout::xmb ? 0.15 : 0.6;
	}

	QString library_page::sort_name() const
	{
		switch (m_sort)
		{
		case sort_mode::name: return QCoreApplication::translate("bpm", "Name (A-Z)");
		case sort_mode::name_desc: return QCoreApplication::translate("bpm", "Name (Z-A)");
		case sort_mode::last_played: return QCoreApplication::translate("bpm", "Last played");
		case sort_mode::playtime: return QCoreApplication::translate("bpm", "Play time");
		case sort_mode::count: break;
		}
		return {};
	}

	QString library_page::layout_name() const
	{
		switch (m_layout)
		{
		case library_layout::grid: return QCoreApplication::translate("bpm", "Grid");
		case library_layout::xmb: return QCoreApplication::translate("bpm", "XMB");
		case library_layout::list: return QCoreApplication::translate("bpm", "List");
		case library_layout::count: break;
		}
		return {};
	}

	void library_page::select(s64 index)
	{
		if (m_games.empty()) return;

		const usz new_index = static_cast<usz>(std::clamp<s64>(index, 0, static_cast<s64>(m_games.size()) - 1));

		if (new_index != m_selected)
		{
			m_selected = new_index;
			m_selection_time = 0.0;
			m_info_anim = 0.0;
			play_ui_sound(ui_sound::cursor);
		}
	}

	void library_page::open_filters()
	{
		auto page = std::make_unique<list_page>(m_window, QT_TRANSLATE_NOOP("bpm", "Filters"), QT_TRANSLATE_NOOP("bpm", "Library"));
		auto item_collections = std::make_shared<std::vector<QString>>();

		page->set_builder([this, item_collections]()
		{
			std::vector<list_item> items;
			item_collections->clear();
			items.push_back({ .label = QCoreApplication::translate("bpm", "Categories"), .is_header = true });

			const std::vector<game_ptr> view = filtered(m_filter, false);

			for (usz i = 0; i < static_cast<usz>(game_category::count); i++)
			{
				const game_category category = static_cast<game_category>(i);
				const usz count = std::count_if(view.cbegin(), view.cend(), [category](const game_ptr& g) { return g->category == category; });

				list_item item;
				item.label = game_library::category_name(category);
				item.value = [count]() { return QString::number(count); };
				item.checked = [this, category]() { return category_shown(category); };
				item.change = [this, category](int) { set_category_shown(category, !category_shown(category)); };
				items.push_back(std::move(item));
			}

			items.push_back({ .label = QCoreApplication::translate("bpm", "Show"), .is_header = true });

			bool collections_header = false;

			for (const filter& f : filters())
			{
				if (f.is_collection && !std::exchange(collections_header, true))
				{
					items.push_back({ .label = QCoreApplication::translate("bpm", "Collections"), .is_header = true });
				}

				list_item item;
				item.label = f.name;
				item.value = [count = f.count]() { return QString::number(count); };
				item.checked = [this, id = f.id]() { return m_filter == id; };
				item.activate = [this, id = f.id]()
				{
					set_filter(id);
					m_window.pop_page();
				};

				if (f.is_collection)
				{
					item.description = QCoreApplication::translate("bpm", "Press Triangle to rename or delete this collection.\n\nGames are added to collections in their options.");
				}

				item_collections->resize(items.size());
				item_collections->push_back(f.is_collection ? f.name : QString());
				items.push_back(std::move(item));
			}

			if (!collections_header)
			{
				items.push_back({ .label = QCoreApplication::translate("bpm", "Collections"), .is_header = true });
			}

			list_item create;
			create.label = QCoreApplication::translate("bpm", "New collection...");
			create.description = QCoreApplication::translate("bpm", "Collections group your games, like in Steam. Add games to a collection in the options of a game.");
			create.activate = [this]()
			{
				m_window.ask_text({
					.title = QCoreApplication::translate("bpm", "New Collection"),
					.description = QCoreApplication::translate("bpm", "Enter the name of the new collection."),
					.max_length = 64,
					.validate = [this](const QString& text) -> QString
					{
						if (text.trimmed().isEmpty()) return QCoreApplication::translate("bpm", "The name can't be empty.");
						if (m_window.library().collections().contains(text.trimmed())) return QCoreApplication::translate("bpm", "A collection with this name already exists.");
						return {};
					},
					.accepted = [this](const QString& text) { m_window.library().create_collection(text); },
				});
			};
			items.push_back(std::move(create));

			return items;
		});

		list_page* raw = page.get();
		page->add_button(button::triangle, QT_TRANSLATE_NOOP("bpm", "Manage"), [this, raw, item_collections]()
		{
			const usz index = raw->selected();
			const QString collection = index < item_collections->size() ? item_collections->at(index) : QString();

			if (collection.isEmpty())
			{
				play_ui_sound(ui_sound::error);
				return;
			}

			std::vector<dialog_button> buttons;
			buttons.push_back({ QCoreApplication::translate("bpm", "Cancel"), nullptr });
			buttons.push_back({ QCoreApplication::translate("bpm", "Rename"), [this, collection]()
			{
				m_window.ask_text({
					.title = QCoreApplication::translate("main_window", "Rename Collection"),
					.text = collection,
					.max_length = 64,
					.validate = [this, collection](const QString& text) -> QString
					{
						if (text.trimmed().isEmpty()) return QCoreApplication::translate("bpm", "The name can't be empty.");
						if (text.trimmed() != collection && m_window.library().collections().contains(text.trimmed())) return QCoreApplication::translate("bpm", "A collection with this name already exists.");
						return {};
					},
					.accepted = [this, collection](const QString& text)
					{
						const bool was_current = m_filter == collection_prefix + collection;
						m_window.library().rename_collection(collection, text);
						if (was_current) set_filter(collection_prefix + text.trimmed());
					},
				});
			} });
			buttons.push_back({ QCoreApplication::translate("bpm", "Delete"), [this, collection]()
			{
				m_window.ask(QCoreApplication::translate("bpm", "Delete Collection"), QCoreApplication::translate("bpm", "Delete the collection \"%0\"?\nThe games themselves are not removed.").arg(collection), QCoreApplication::translate("bpm", "Delete"), [this, collection]()
				{
					m_window.library().remove_collection(collection);
				}, true);
			}, button_style::danger });

			m_window.push_page(std::make_unique<message_dialog>(m_window, collection, QCoreApplication::translate("bpm", "What do you want to do with this collection?"), std::move(buttons), 0));
		});

		m_window.push_page(std::move(page));
	}

	void library_page::on_button(button btn, bool is_repeat)
	{
		switch (btn)
		{
		case button::square:
			if (!is_repeat)
			{
				play_ui_sound(ui_sound::accept);
				open_filters();
			}
			return;
		case button::triangle:
			if (!is_repeat)
			{
				constexpr std::array order{ sort_mode::name, sort_mode::name_desc, sort_mode::last_played, sort_mode::playtime };
				const auto it = std::find(order.cbegin(), order.cend(), m_sort);
				m_sort = it == order.cend() || it + 1 == order.cend() ? order.front() : *(it + 1);
				m_window.get_gui_settings()->SetValue(settings::library_sort, static_cast<int>(m_sort));
				play_ui_sound(ui_sound::cursor);
				rebuild(true);
			}
			return;
		case button::select:
			if (!is_repeat)
			{
				const game_ptr focused = focused_game();
				m_layout = static_cast<library_layout>((static_cast<int>(m_layout) + 1) % static_cast<int>(library_layout::count));
				m_window.get_gui_settings()->SetValue(settings::library_layout, static_cast<int>(m_layout));
				play_ui_sound(ui_sound::cursor);
				rebuild();

				for (usz i = 0; focused && i < m_games.size(); i++)
				{
					if (m_games[i] == focused) m_selected = i;
				}
				m_xmb_scroll = static_cast<qreal>(m_selected);
				m_scroll = m_scroll_target = 0.0;
			}
			return;
		case button::confirm:
			if (game_ptr game = focused_game())
			{
				play_ui_sound(ui_sound::accept);
				m_window.push_page(std::make_unique<details_page>(m_window, game));
			}
			return;
		case button::r3:
			if (game_ptr game = focused_game())
			{
				m_window.launch_game(game, m_layout == library_layout::grid ? m_grid.selected_rect() : m_focused_rect);
			}
			return;
		case button::l3:
			if (game_ptr game = focused_game(); game && !is_repeat)
			{
				play_ui_sound(ui_sound::accept);
				m_window.push_page(make_game_options_page(m_window, game));
			}
			return;
		default:
			break;
		}

		if (m_layout == library_layout::grid)
		{
			const game_ptr before = m_grid.selected_game();
			m_grid.on_button(btn);
			if (m_grid.selected_game() != before) m_selection_time = 0.0;
			return;
		}

		const s64 sel = static_cast<s64>(m_selected);

		switch (btn)
		{
		case button::up: select(sel - 1); break;
		case button::down: select(sel + 1); break;
		case button::left:
		case button::l2: select(sel - 8); break;
		case button::right:
		case button::r2: select(sel + 8); break;
		default: break;
		}
	}

	std::vector<hint> library_page::hints() const
	{
		std::vector<hint> result;
		result.push_back({ button::square, QCoreApplication::translate("bpm", "Filter") });
		result.push_back({ button::triangle, QCoreApplication::translate("bpm", "Sort") });
		result.push_back({ button::select, QCoreApplication::translate("bpm", "Layout") });

		if (focused_game())
		{
			result.push_back({ button::l3, QCoreApplication::translate("bpm", "Options") });
			result.push_back({ button::r3, QCoreApplication::translate("bpm", "Play") });
			result.push_back({ button::confirm, QCoreApplication::translate("bpm", "Details") });
		}

		return result;
	}

	void library_page::update(double dt)
	{
		m_scroll = approach(m_scroll, m_scroll_target, dt, 12.0);
		m_xmb_scroll = approach(m_xmb_scroll, static_cast<qreal>(m_selected), dt, 16.0);
		m_info_anim = approach(m_info_anim, 1.0, dt, 9.0);
		m_selection_time += dt;
		m_grid.update(dt);
	}

	void library_page::paint(QPainter& p, const QSizeF& size)
	{
		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		paint_header(p, size);

		if (m_games.empty())
		{
			p.setFont(make_font(28));
			draw_text_shadowed(p, QRectF(0, view_top + 120, size.width(), 60), Qt::AlignCenter,
				m_window.library().is_loading() ? QCoreApplication::translate("bpm", "Loading games...") : QCoreApplication::translate("bpm", "No games in \"%0\"").arg(filter_name(m_filter)), colors::text_dim);
			p.restore();
			return;
		}

		switch (m_layout)
		{
		case library_layout::grid: paint_grid(p, size); break;
		case library_layout::xmb: paint_xmb(p, size); break;
		case library_layout::list:
		case library_layout::count: paint_list(p, size); break;
		}

		p.restore();
	}

	void library_page::paint_header(QPainter& p, const QSizeF& size)
	{
		const QFont chip_font = make_font(21, QFont::Bold, 1.0);
		p.setFont(chip_font);

		qreal x = metrics::margin;

		const auto chip = [&](const QString& text, bool strong)
		{
			const qreal w = text_width(p, chip_font, text) + 40;
			const QRectF rect(x, header_y, w, header_h);
			const QColor fg = draw_button_plate(p, rect, strong ? 1.0 : 0.0, button_style::normal, header_h / 2);
			p.setPen(fg);
			p.setFont(chip_font);
			p.drawText(rect, Qt::AlignCenter | Qt::TextDontClip, text);
			x += w + 14;
		};

		const qreal glyph_w = button_glyph_width(button::square, 30);
		draw_button_glyph(p, button::square, QPointF(x + glyph_w / 2, header_y + header_h / 2), 30);
		x += glyph_w + 12;

		chip(QStringLiteral("%0  %1").arg(filter_name(m_filter).toUpper()).arg(m_games.size()), true);
		chip(QCoreApplication::translate("bpm", "Sort: %0").arg(sort_name()).toUpper(), false);
		chip(QCoreApplication::translate("bpm", "Layout: %0").arg(layout_name()).toUpper(), false);

		if (m_layout == library_layout::grid)
		{
			if (const game_ptr game = focused_game())
			{
				const QFont title_font = make_font(24, QFont::DemiBold);
				p.setFont(title_font);
				const qreal w = size.width() - metrics::margin - x - 20;
				draw_text_shadowed(p, QRectF(x + 20, header_y, w, header_h), Qt::AlignRight | Qt::AlignVCenter, elide_text(p, title_font, game->title, w), colors::text);
			}
		}
	}

	void library_page::paint_grid(QPainter& p, const QSizeF& size)
	{
		const qreal view_bottom = size.height() - metrics::bottom_bar_height - 10.0;
		const qreal view_h = view_bottom - view_top;

		m_grid.layout(size.width() - 2.0 * metrics::margin);

		{
			const qreal pitch = m_grid.pitch();
			const qreal row_y = m_grid.selected_row_y();
			qreal target = m_scroll_target;
			if (row_y - target < pitch * 0.3) target = row_y - pitch * 0.3;
			if (row_y + pitch - target > view_h - pitch * 0.1) target = row_y + pitch - view_h + pitch * 0.1;
			m_scroll_target = std::clamp(target, 0.0, std::max(0.0, m_grid.content_height() - view_h + 40.0));
		}

		p.save();
		p.setClipRect(QRectF(0, view_top - 24, size.width(), view_h + 24));
		m_grid.paint(p, QPointF(metrics::margin, view_top + 10 - m_scroll), view_top, view_bottom, true);
		p.restore();
	}

	QRectF library_page::xmb_item_rect(qreal offset, qreal origin_x) const
	{
		const qreal center_x = origin_x + xmb_focus_x + xmb_focus_w / 2.0;

		qreal y = 0.0;
		qreal t = 0.0; // 0 = focused size, 1 = item size

		if (offset >= 1.0)
		{
			y = xmb_next_first_y + (offset - 1.0) * xmb_item_pitch;
			t = 1.0;
		}
		else if (offset >= 0.0)
		{
			y = lerp(xmb_focus_y, xmb_next_first_y, offset);
			t = offset;
		}
		else if (offset >= -1.0)
		{
			y = lerp(xmb_focus_y, xmb_prev_last_y, -offset);
			t = -offset;
		}
		else
		{
			y = xmb_prev_last_y + (offset + 1.0) * xmb_item_pitch;
			t = 1.0;
		}

		const qreal w = lerp(xmb_focus_w, xmb_item_w, t);
		const qreal h = lerp(xmb_focus_h, xmb_item_h, t);

		const qreal x = lerp(origin_x + xmb_focus_x, center_x - w / 2.0, t);
		return QRectF(x, y, w, h);
	}

	void library_page::paint_xmb(QPainter& p, const QSizeF& size)
	{
		const qreal origin_x = std::max(0.0, (size.width() - 1920.0) / 2.0);
		const qreal text_x = origin_x + xmb_focus_x + xmb_focus_w + 44.0;
		const qreal text_w = size.width() - text_x - metrics::margin;

		const QFont title_font = make_font(23, QFont::Normal);
		const QFont focus_title_font = make_font(34, QFont::DemiBold);
		const QFont info_font = make_font(20, QFont::Normal);

		const qreal fade_top = view_top;

		const s64 first = std::max<s64>(0, static_cast<s64>(std::floor(m_xmb_scroll)) - 4);
		const s64 last = std::min<s64>(static_cast<s64>(m_games.size()) - 1, static_cast<s64>(std::ceil(m_xmb_scroll)) + 9);

		for (s64 i = first; i <= last; i++)
		{
			const qreal offset = static_cast<qreal>(i) - m_xmb_scroll;
			const QRectF rect = xmb_item_rect(offset, origin_x);

			if (rect.bottom() < 0.0 || rect.top() > size.height())
			{
				continue;
			}

			const game_ptr& game = m_games[static_cast<usz>(i)];
			const bool focused = static_cast<usz>(i) == m_selected;
			const qreal closeness = std::clamp(1.0 - std::abs(offset), 0.0, 1.0);

			qreal opacity = 1.0;
			if (rect.top() < fade_top)
			{
				opacity = std::clamp((rect.bottom() - fade_top) / xmb_item_h, 0.0, 1.0);
			}

			p.save();
			p.setOpacity(p.opacity() * opacity);

			m_window.draw_game_icon(p, rect, game, focused);

			if (focused)
			{
				m_focused_rect = rect;
			}

			if (closeness > 0.0)
			{
				const qreal slide = (1.0 - m_info_anim) * 14.0;
				const qreal info_opacity = closeness * (focused ? m_info_anim : 1.0);

				p.save();
				p.setOpacity(p.opacity() * info_opacity);

				p.setFont(focus_title_font);
				draw_text_shadowed(p, QRectF(text_x + slide, rect.center().y() - 46, text_w, 46), Qt::AlignLeft | Qt::AlignBottom, elide_text(p, focus_title_font, game->title, text_w), colors::text);

				QStringList parts;
				if (const QString playtime = game_library::format_playtime(game->playtime_ms); !playtime.isEmpty())
				{
					parts << playtime;
				}
				parts << game_library::format_last_played(game->last_played);

				if (const QString update = game_library::update_version(game); !update.isEmpty())
				{
					parts << QCoreApplication::translate("bpm", "Update available: %0").arg(update);
				}

				p.setFont(info_font);
				draw_text_shadowed(p, QRectF(text_x + slide, rect.center().y() + 4, text_w, 30), Qt::AlignLeft | Qt::AlignTop, elide_text(p, info_font, parts.join(QStringLiteral("  |  ")), text_w), QColor(225, 230, 238));
				p.restore();
			}

			// Smaller title next to the other icons
			if (closeness < 1.0)
			{
				p.save();
				p.setOpacity(p.opacity() * (1.0 - closeness) * 0.9);
				p.setFont(title_font);
				const qreal small_x = rect.right() + 44.0;
				const qreal small_w = size.width() - small_x - metrics::margin;
				draw_text_shadowed(p, QRectF(small_x, rect.top(), small_w, rect.height()), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, title_font, game->title, small_w), colors::text);
				p.restore();
			}

			p.restore();
		}
	}

	void library_page::paint_list(QPainter& p, const QSizeF& size)
	{
		const qreal view_bottom = size.height() - metrics::bottom_bar_height - 10.0;
		const qreal view_h = view_bottom - list_top;
		const qreal list_w = size.width() - 2 * metrics::margin;

		// Keep the selection visible
		{
			const qreal row_y = m_selected * list_row_h;
			qreal target = m_scroll_target;
			if (row_y - target < list_row_h * 1.5) target = row_y - list_row_h * 1.5;
			if (row_y + list_row_h - target > view_h - list_row_h * 1.5) target = row_y + list_row_h - view_h + list_row_h * 1.5;
			m_scroll_target = std::clamp(target, 0.0, std::max(0.0, m_games.size() * list_row_h - view_h));
		}

		p.save();
		p.setClipRect(QRectF(0, list_top - 10, size.width(), view_h + 20));

		const QFont title_font = make_font(26, QFont::DemiBold);
		const QFont info_font = make_font(20);

		// Center the two lines of text inside the row
		const qreal title_line_h = QFontMetricsF(title_font).height();
		const qreal info_line_h = QFontMetricsF(info_font).height();
		constexpr qreal line_gap = 2.0;

		const usz first = static_cast<usz>(std::max(0.0, m_scroll / list_row_h - 1));

		for (usz i = first; i < m_games.size(); i++)
		{
			const qreal y = list_top + i * list_row_h - m_scroll;

			if (y > view_bottom)
			{
				break;
			}

			const game_ptr& game = m_games[i];
			const bool selected = i == m_selected;
			const QRectF row(metrics::margin, y + 4, list_w, list_row_h - 8);

			const QColor fg = draw_button_plate(p, row, selected ? 1.0 : 0.0, button_style::normal, 10.0);

			const QRectF icon_rect(row.left() + 10, row.top() + 6, (row.height() - 12) * 320.0 / 176.0, row.height() - 12);
			m_window.draw_game_icon(p, icon_rect, game, selected);

			if (selected)
			{
				m_focused_rect = icon_rect;
			}

			const QColor dim = selected ? colors::focus_dim : QColor(190, 198, 210);

			// Right side: play time and last played
			p.setFont(info_font);
			const QString last = game_library::format_last_played(game->last_played);
			const QString playtime = game_library::format_playtime(game->playtime_ms);
			const qreal right_w = std::max(text_width(p, info_font, last), text_width(p, info_font, playtime)) + 8;
			p.setPen(dim);
			const qreal right_top = row.center().y() - (2 * info_line_h + line_gap) / 2;
			p.drawText(QRectF(row.right() - right_w - 24, right_top, right_w, info_line_h), Qt::AlignRight | Qt::AlignVCenter, last);
			p.drawText(QRectF(row.right() - right_w - 24, right_top + info_line_h + line_gap, right_w, info_line_h), Qt::AlignRight | Qt::AlignVCenter, playtime);

			const qreal text_x = icon_rect.right() + 24;
			const qreal text_w = row.right() - right_w - 48 - text_x;

			p.setFont(title_font);
			p.setPen(fg);
			const qreal text_top = row.center().y() - (title_line_h + line_gap + info_line_h) / 2;
			p.drawText(QRectF(text_x, text_top, text_w, title_line_h), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, title_font, game->title, text_w));

			QString info = game->serial + QStringLiteral("  |  ") + game->info->localized_category + (game->savestate.empty() ? QString() : QStringLiteral("  |  ") + QCoreApplication::translate("bpm", "Savestate"));

			if (const QString update = game_library::update_version(game); !update.isEmpty())
			{
				info += QStringLiteral("  |  ") + QCoreApplication::translate("bpm", "Update available: %0").arg(update);
			}

			// Region, disc or digital and PlayStation Move
			const qreal info_top = text_top + title_line_h + line_gap;
			const qreal badge_h = std::round(info_line_h * 0.8);
			qreal info_x = text_x;

			const auto badge = [&](const QImage& icon)
			{
				if (icon.isNull()) return;
				const qreal bw = badge_h * icon.width() / std::max(1, icon.height());
				p.drawImage(QRectF(info_x, info_top + (info_line_h - badge_h) / 2, bw, badge_h), icon);
				info_x += bw + 8;
			};

			if (const QString region = game_library::region_code(game->serial); !region.isEmpty()) badge(game_library::badge_icon(region));
			if (game->category == game_category::disc) badge(game_library::badge_icon(QStringLiteral("rom"), dim));
			else if (game->category == game_category::hdd) badge(game_library::badge_icon(QStringLiteral("psn"), dim));
			if (game_library::supports_move(game)) badge(game_library::badge_icon(QStringLiteral("psmove"), dim));

			if (info_x > text_x) info_x += 4;

			p.setFont(info_font);
			p.setPen(dim);
			const qreal info_w = text_x + text_w - info_x;
			p.drawText(QRectF(info_x, info_top, info_w, info_line_h), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, info_font, info, info_w));
		}

		p.restore();
	}
}
