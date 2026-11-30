#include "stdafx.h"
#include "bpm_home_page.h"
#include "bpm_details_page.h"
#include "bpm_main_page.h"
#include "bpm_option_pages.h"
#include "bpm_window.h"
#include "bpm_dialog.h"

#include <QCoreApplication>
#include <QFutureWatcher>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QtConcurrent>

#include <algorithm>

namespace bpm
{
	static constexpr qreal cover_shelf_h = 300.0;
	static constexpr qreal save_card_w = 420.0;
	static constexpr qreal save_card_h = 236.0;
	static constexpr qreal shelf_gap = 28.0;
	static constexpr qreal header_h = 50.0;
	static constexpr qreal info_h = 86.0;
	static constexpr usz max_recent = 20;

	// The XMB waits a moment before it shows the background picture of the focused game
	static constexpr double backdrop_delay = 0.5;

	static QString format_saved(const QDateTime& time)
	{
		const qint64 secs = time.secsTo(QDateTime::currentDateTime());

		if (secs < 60) return QCoreApplication::translate("bpm", "Saved just now");
		if (secs < 3600) return QCoreApplication::translate("bpm", "Saved %0 min ago").arg(secs / 60);
		if (secs < 86400) return QCoreApplication::translate("bpm", "Saved %0 h ago").arg(secs / 3600);
		if (secs < 86400 * 14) return QCoreApplication::translate("bpm", "Saved %0 days ago").arg(secs / 86400);
		return QCoreApplication::translate("bpm", "Saved %0").arg(format_date(time.date()));
	}

	home_page::home_page(window& win)
		: page(win)
	{
		on_library_changed();
	}

	void home_page::on_enter()
	{
		m_enter_anim = 0.0;
	}

	void home_page::on_library_changed()
	{
		const game_library& lib = m_window.library();
		const std::vector<game_ptr>& recent = lib.recent();

		const auto assign = [](shelf& s, std::vector<game_ptr> games)
		{
			const game_ptr previous = s.selected < s.games.size() ? s.games[s.selected] : nullptr;

			s.games = std::move(games);
			s.selected = 0;

			for (usz i = 0; i < s.games.size(); i++)
			{
				if (s.games[i] == previous) s.selected = i;
			}

			s.focus.assign(s.games.size(), 0.0);
		};

		// Recently played games, newest first
		std::vector<game_ptr> played;

		for (const game_ptr& game : recent)
		{
			if (played.size() >= max_recent) break;
			if (game->last_played.isValid()) played.push_back(game);
		}

		m_recent_is_fallback = played.empty();

		if (m_recent_is_fallback)
		{
			played.assign(recent.begin(), recent.begin() + std::min(recent.size(), max_recent));
		}

		assign(m_shelves[shelf_recent], std::move(played));

		// Savestates, newest first
		std::vector<game_ptr> saves;

		for (const game_ptr& game : recent)
		{
			if (!game->savestate.empty()) saves.push_back(game);
		}

		std::stable_sort(saves.begin(), saves.end(), [](const game_ptr& a, const game_ptr& b) { return a->savestate_time > b->savestate_time; });
		load_previews(saves);
		assign(m_shelves[shelf_saves], std::move(saves));

		if (m_shelves[m_row].games.empty())
		{
			for (usz i = 0; i < shelf_count; i++)
			{
				if (!m_shelves[i].games.empty())
				{
					m_row = i;
					break;
				}
			}
		}
	}

	void home_page::load_previews(const std::vector<game_ptr>& games)
	{
		std::vector<std::string> paths;

		for (const game_ptr& game : games)
		{
			const std::string path = game_library::savestate_preview_path(game->savestate);

			if (!m_previews.contains(path))
			{
				m_previews[path] = {};
				paths.push_back(path);
			}
		}

		if (paths.empty())
		{
			return;
		}

		using result_t = std::vector<std::pair<std::string, QImage>>;

		auto* watcher = new QFutureWatcher<result_t>(&m_window);
		QObject::connect(watcher, &QFutureWatcher<result_t>::finished, &m_window, [this, watcher]()
		{
			watcher->deleteLater();

			for (auto& [path, image] : watcher->result())
			{
				if (image.isNull())
				{
					m_previews.erase(path);
				}
				else
				{
					m_previews[path] = QPixmap::fromImage(std::move(image));
				}
			}
		});

		watcher->setFuture(QtConcurrent::run([paths = std::move(paths)]()
		{
			result_t result;

			for (const std::string& path : paths)
			{
				QImage image(QString::fromStdString(path));
				result.emplace_back(path, image.height() > 360 ? image.scaledToHeight(360, Qt::SmoothTransformation) : std::move(image));
			}

			return result;
		}));
	}

	bool home_page::at_top() const
	{
		for (usz row = 0; row < m_row; row++)
		{
			if (!m_shelves[row].games.empty())
			{
				return false;
			}
		}

		return true;
	}

	game_ptr home_page::focused_game() const
	{
		const shelf& s = m_shelves[m_row];
		return s.selected < s.games.size() ? s.games[s.selected] : nullptr;
	}

	QPixmap home_page::backdrop() const
	{
		if (m_selection_time < backdrop_delay)
		{
			return {};
		}

		if (const game_ptr game = focused_game())
		{
			return m_window.library().background(game);
		}

		return {};
	}

	qreal home_page::backdrop_dim() const
	{
		return 0.45;
	}

	QSizeF home_page::tile_size(usz id) const
	{
		if (id == shelf_saves)
		{
			return { save_card_w, save_card_h };
		}

		const game_library& lib = m_window.library();

		if (lib.get_art_mode() == art_mode::icons)
		{
			return { icon_max_width, icon_max_height };
		}

		return { cover_shelf_h * lib.art_aspect(), cover_shelf_h };
	}

	void home_page::select_row(usz row)
	{
		if (row == m_row || row >= shelf_count || m_shelves[row].games.empty())
		{
			return;
		}

		m_row = row;
		play_ui_sound(ui_sound::cursor);
	}

	void home_page::on_button(button btn, bool is_repeat)
	{
		const game_ptr before = focused_game();
		shelf& s = m_shelves[m_row];

		switch (btn)
		{
		case button::left:
			if (s.selected > 0)
			{
				s.selected--;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::right:
			if (s.selected + 1 < s.games.size())
			{
				s.selected++;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::l1:
			if (s.selected > 0)
			{
				s.selected = s.selected > 5 ? s.selected - 5 : 0;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::r1:
			if (s.selected + 1 < s.games.size())
			{
				s.selected = std::min(s.selected + 5, s.games.size() - 1);
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::up:
		{
			usz row = m_row;
			while (row > 0 && m_shelves[row - 1].games.empty()) row--;

			if (row > 0)
			{
				select_row(row - 1);
			}
			break;
		}
		case button::down:
			select_row(m_row + 1);
			break;
		case button::confirm:
			if (const game_ptr game = focused_game(); game && !is_repeat)
			{
				if (m_row == shelf_saves)
				{
					m_window.launch_game(game, s.selected_rect, cfg_mode::custom, game->savestate);
				}
				else
				{
					play_ui_sound(ui_sound::accept);
					m_window.push_page(std::make_unique<details_page>(m_window, game));
				}
			}
			return;
		case button::square:
			if (const game_ptr game = focused_game(); game && !is_repeat)
			{
				m_window.launch_game(game, s.selected_rect);
			}
			return;
		case button::triangle:
			if (const game_ptr game = focused_game(); game && !is_repeat)
			{
				play_ui_sound(ui_sound::accept);
				m_window.push_page(make_game_options_page(m_window, game));
			}
			return;
		default:
			break;
		}

		// Only load another background if another game got the focus
		if (focused_game() != before)
		{
			m_selection_time = 0.0;
		}
	}

	std::vector<hint> home_page::hints() const
	{
		std::vector<hint> result;

		if (focused_game())
		{
			result.push_back({ button::triangle, QCoreApplication::translate("bpm", "Options") });
			result.push_back({ button::square, QCoreApplication::translate("bpm", "Play") });
			result.push_back({ button::confirm, m_row == shelf_saves ? QCoreApplication::translate("bpm", "Resume") : QCoreApplication::translate("bpm", "Details") });
		}

		return result;
	}

	void home_page::update(double dt)
	{
		m_enter_anim = approach(m_enter_anim, 1.0, dt, 8.0);
		m_selection_time += dt;
		m_scroll = approach(m_scroll, m_scroll_target, dt, 12.0);

		for (usz id = 0; id < shelf_count; id++)
		{
			shelf& s = m_shelves[id];
			s.scroll = approach(s.scroll, s.scroll_target, dt, 12.0);

			for (usz i = 0; i < s.focus.size(); i++)
			{
				s.focus[i] = approach(s.focus[i], id == m_row && i == s.selected ? 1.0 : 0.0, dt, 18.0);
			}
		}
	}

	void home_page::paint_header(QPainter& p, qreal y, const QString& text)
	{
		p.setFont(make_font(20, QFont::Bold, 2.0));
		draw_text_shadowed(p, QRectF(metrics::margin, y, 1200, 36), Qt::AlignLeft | Qt::AlignVCenter, text.toUpper(), QColor(220, 226, 234));
	}

	void home_page::paint(QPainter& p, const QSizeF& size)
	{
		if (m_shelves[shelf_recent].games.empty() && m_shelves[shelf_saves].games.empty())
		{
			paint_empty(p, size);
			return;
		}

		const qreal width = size.width() - 2 * metrics::margin;
		const qreal view_top = main_page::content_top;
		const qreal view_bottom = size.height() - metrics::bottom_bar_height - 16;

		const qreal recent_header_y = view_top + 12;
		const qreal recent_top = recent_header_y + header_h;
		const qreal info_y = recent_top + tile_size(shelf_recent).height() + 18;
		const qreal saves_header_y = info_y + info_h + 20;
		const qreal saves_top = saves_header_y + header_h;
		const qreal content_bottom = saves_top + save_card_h + 24;

		// Keep the focused shelf on screen
		m_scroll_target = m_row == shelf_saves ? std::max(0.0, content_bottom - view_bottom) : 0.0;

		const qreal t = ease_out_cubic(m_enter_anim);

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setOpacity(p.opacity() * t);
		p.setClipRect(QRectF(0, view_top - 10, size.width(), view_bottom - view_top + 26));
		p.translate(0, (1.0 - t) * 30.0 - m_scroll);

		const shelf& recent = m_shelves[shelf_recent];
		const shelf& saves = m_shelves[shelf_saves];

		// Recently played
		paint_header(p, recent_header_y, m_recent_is_fallback ? QCoreApplication::translate("bpm", "Games") : QCoreApplication::translate("bpm", "Recently played"));
		paint_shelf(p, shelf_recent, recent_top, width);

		// Info of the selected game
		if (recent.selected < recent.games.size())
		{
			const game_ptr& game = recent.games[recent.selected];
			const QFont title_font = make_font(30, QFont::Bold);
			p.setFont(title_font);
			draw_text_shadowed(p, QRectF(metrics::margin, info_y, width, 42), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, title_font, game->title, width), m_row == shelf_recent ? colors::text : QColor(205, 212, 222));

			QStringList stats;
			if (const QString playtime = game_library::format_playtime(game->playtime_ms); !playtime.isEmpty()) stats << playtime;
			stats << game_library::format_last_played(game->last_played);
			stats << game->serial;

			const QFont stats_font = make_font(21, QFont::DemiBold);
			p.setFont(stats_font);
			draw_text_shadowed(p, QRectF(metrics::margin, info_y + 44, width, 32), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, stats_font, stats.join(QStringLiteral("  |  ")), width), QColor(205, 212, 222));
		}

		// Savestates
		paint_header(p, saves_header_y, saves.games.empty() ? QCoreApplication::translate("bpm", "Savestates") : QCoreApplication::translate("bpm", "Savestates") + QStringLiteral("  |  ") + QString::number(saves.games.size()));

		if (saves.games.empty())
		{
			p.setFont(make_font(22));
			draw_text_shadowed(p, QRectF(metrics::margin, saves_header_y + 38, width, 32), Qt::AlignLeft | Qt::AlignVCenter,
				QCoreApplication::translate("bpm", "No savestates yet. Use \"Save State\" in the home menu while playing to continue later from here."), colors::text_dim);
		}
		else
		{
			paint_shelf(p, shelf_saves, saves_top, width);
		}

		p.restore();
	}

	void home_page::paint_shelf(QPainter& p, usz id, qreal top, qreal width)
	{
		shelf& s = m_shelves[id];
		const QSizeF tile = tile_size(id);
		const qreal pitch = tile.width() + shelf_gap;

		// Scroll so the selected tile stays visible, with a peek at the next one
		const qreal sel_x = s.selected * pitch;
		qreal target = s.scroll_target;
		const qreal peek = std::min(pitch * 0.5, std::max(0.0, width - tile.width()) / 2);
		if (sel_x - target < (s.selected ? peek : 0.0)) target = sel_x - (s.selected ? peek : 0.0);
		if (sel_x + tile.width() - target > width - (s.selected + 1 < s.games.size() ? peek : 0.0)) target = sel_x + tile.width() - width + (s.selected + 1 < s.games.size() ? peek : 0.0);
		s.scroll_target = std::clamp(target, 0.0, std::max(0.0, s.games.size() * pitch - shelf_gap - width));

		for (usz i = 0; i < s.games.size(); i++)
		{
			const qreal x = metrics::margin + i * pitch - s.scroll;

			if (x + tile.width() < -40 || x > metrics::margin + width + 200)
			{
				continue;
			}

			const qreal focus = i < s.focus.size() ? s.focus[i] : 0.0;
			const qreal grow = 12.0 * focus;
			const QRectF rect(x - grow / 2, top - grow / 2, tile.width() + grow, tile.height() + grow);
			const bool is_selected = id == m_row && i == s.selected;

			if (id == shelf_saves)
			{
				paint_save_card(p, rect, s.games[i], focus);
			}
			else
			{
				m_window.draw_game_art(p, rect, s.games[i], focus, is_selected);
			}

			if (i == s.selected)
			{
				s.selected_rect = rect.translated(0, -m_scroll);
			}
		}
	}

	void home_page::paint_save_card(QPainter& p, const QRectF& rect, const game_ptr& game, qreal focus)
	{
		game_library& lib = m_window.library();

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		draw_button_plate(p, rect, 0.0, button_style::normal, 14.0);

		QPainterPath clip;
		clip.addRoundedRect(rect, 14, 14);
		p.setClipPath(clip, Qt::IntersectClip);

		p.fillRect(rect, colors::deep_midnight);

		const auto preview = m_previews.find(game_library::savestate_preview_path(game->savestate));

		if (preview != m_previews.cend() && !preview->second.isNull())
		{
			draw_pixmap_cover(p, rect, preview->second);
		}
		else if (const QPixmap bg = lib.background(game); !bg.isNull())
		{
			p.save();
			p.setOpacity(p.opacity() * 0.45);
			draw_pixmap_cover(p, rect, bg);
			p.restore();
		}

		QLinearGradient shade(rect.topLeft(), rect.bottomLeft());
		shade.setColorAt(0.45, QColor(0, 0, 0, 0));
		shade.setColorAt(1.0, QColor(0, 0, 0, 225));
		p.fillRect(rect, shade);

		const qreal text_w = rect.width() - 40;
		const QFont title_font = make_font(24, QFont::Bold);
		p.setFont(title_font);
		draw_text_shadowed(p, QRectF(rect.left() + 20, rect.bottom() - 84, text_w, 36), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, title_font, game->title, text_w), colors::text);

		p.setFont(make_font(20, QFont::DemiBold));
		draw_text_shadowed(p, QRectF(rect.left() + 20, rect.bottom() - 48, text_w, 32), Qt::AlignLeft | Qt::AlignVCenter, format_saved(game->savestate_time), QColor(215, 220, 230));

		p.restore();

		// Focus frame on top
		if (focus > 0.0)
		{
			p.save();
			p.setRenderHint(QPainter::Antialiasing, true);
			QColor ring = colors::focus;
			ring.setAlphaF(static_cast<float>(focus));
			p.setPen(QPen(ring, 4.0));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(rect.adjusted(-3, -3, 3, 3), 16, 16);
			QColor glow = colors::accent.lighter(130);
			glow.setAlphaF(static_cast<float>(focus * 0.8));
			p.setPen(QPen(glow, 3.0));
			p.drawRoundedRect(rect.adjusted(-9, -9, 9, 9), 20, 20);
			p.restore();
		}
	}

	void home_page::paint_empty(QPainter& p, const QSizeF& size)
	{
		const bool loading = m_window.library().is_loading();

		p.save();
		p.setFont(make_font(34, QFont::DemiBold));

		const QRectF rect(0, size.height() / 2 - 80, size.width(), 60);
		draw_text_shadowed(p, rect, Qt::AlignCenter, loading ? QCoreApplication::translate("bpm", "Loading games...") : QCoreApplication::translate("bpm", "No games found"), colors::text);

		if (!loading)
		{
			p.setFont(make_font(22));
			draw_text_shadowed(p, rect.translated(0, 60), Qt::AlignCenter, QCoreApplication::translate("bpm", "Add games to the game list in the regular RPCS3 window to see them here."), colors::text_dim);
		}

		p.restore();
	}

	// Lower case letters and digits only, accents removed, so "drakes" finds "Drake's" and "bles-00065" finds "BLES00065"
	static QString normalize_search(const QString& text, bool keep_spaces)
	{
		const QString decomposed = text.normalized(QString::NormalizationForm_KD);
		QString result;
		result.reserve(decomposed.size());

		for (const QChar c : decomposed)
		{
			if (c.isLetterOrNumber())
			{
				result += c.toLower();
			}
			else if (keep_spaces && c.isSpace() && !result.endsWith(' '))
			{
				result += ' ';
			}
		}

		return result.trimmed();
	}

	search_page::search_page(window& win, QString query)
		: page(win)
		, m_grid(win)
	{
		search(query);
	}

	std::vector<game_ptr> search_page::find_games(const std::vector<game_ptr>& games, const QString& query)
	{
		const QStringList words = normalize_search(query, true).split(' ', Qt::SkipEmptyParts);
		const QString compact_query = normalize_search(query, false);

		if (words.isEmpty())
		{
			return {};
		}

		struct match
		{
			game_ptr game;
			int rank;
		};

		std::vector<match> matches;

		for (const game_ptr& game : games)
		{
			const QString title = normalize_search(game->title, true);
			const QString compact_title = normalize_search(game->title, false);
			const QString serial = normalize_search(game->serial, false);

			if (serial.contains(compact_query))
			{
				matches.push_back({ game, serial == compact_query ? 0 : 2 });
				continue;
			}

			const bool all_words = std::all_of(words.cbegin(), words.cend(), [&](const QString& w) { return title.contains(w) || compact_title.contains(w); });

			if (all_words || compact_title.contains(compact_query))
			{
				// Titles that start with the search come first
				matches.push_back({ game, compact_title.startsWith(compact_query) ? 1 : 3 });
			}
		}

		std::stable_sort(matches.begin(), matches.end(), [](const match& a, const match& b)
		{
			if (a.rank != b.rank) return a.rank < b.rank;
			return a.game->title.compare(b.game->title, Qt::CaseInsensitive) < 0;
		});

		std::vector<game_ptr> result;
		result.reserve(matches.size());

		for (match& m : matches)
		{
			result.push_back(std::move(m.game));
		}

		return result;
	}

	void search_page::search(const QString& query)
	{
		m_query = query;
		m_grid.set_games(find_games(m_window.library().all(), query));
		m_scroll = m_scroll_target = 0.0;
		m_selection_time = 0.0;
	}

	void search_page::on_library_changed()
	{
		m_grid.set_games(find_games(m_window.library().all(), m_query), true);
	}

	void search_page::edit_search()
	{
		m_window.ask_text({
			.title = QCoreApplication::translate("bpm", "Search"),
			.description = QCoreApplication::translate("bpm", "Search the library by title or serial (e.g. BLES00065)."),
			.text = m_query,
			.max_length = 64,
			.accepted = [this](const QString& text)
			{
				if (const QString query = text.trimmed(); !query.isEmpty())
				{
					search(query);
				}
			},
		});
	}

	QPixmap search_page::backdrop() const
	{
		if (m_selection_time < backdrop_delay)
		{
			return {};
		}

		if (const game_ptr game = focused_game())
		{
			return m_window.library().background(game);
		}

		return {};
	}

	void search_page::on_button(button btn, bool is_repeat)
	{
		switch (btn)
		{
		case button::cancel:
			play_ui_sound(ui_sound::cancel);
			m_window.pop_page();
			return;
		case button::select:
			if (!is_repeat)
			{
				play_ui_sound(ui_sound::accept);
				edit_search();
			}
			return;
		case button::confirm:
			if (const game_ptr game = focused_game(); game && !is_repeat)
			{
				play_ui_sound(ui_sound::accept);
				m_window.push_page(std::make_unique<details_page>(m_window, game));
			}
			return;
		case button::square:
			if (const game_ptr game = focused_game(); game && !is_repeat)
			{
				m_window.launch_game(game, m_grid.selected_rect());
			}
			return;
		case button::triangle:
			if (const game_ptr game = focused_game(); game && !is_repeat)
			{
				play_ui_sound(ui_sound::accept);
				m_window.push_page(make_game_options_page(m_window, game));
			}
			return;
		default:
			break;
		}

		const game_ptr before = m_grid.selected_game();
		m_grid.on_button(btn);

		if (m_grid.selected_game() != before)
		{
			m_selection_time = 0.0;
		}
	}

	std::vector<hint> search_page::hints() const
	{
		std::vector<hint> result{ { button::select, QCoreApplication::translate("bpm", "Edit Search") } };

		if (focused_game())
		{
			result.push_back({ button::triangle, QCoreApplication::translate("bpm", "Options") });
			result.push_back({ button::square, QCoreApplication::translate("bpm", "Play") });
			result.push_back({ button::confirm, QCoreApplication::translate("bpm", "Details") });
		}

		result.push_back({ button::cancel, QCoreApplication::translate("bpm", "Back") });
		return result;
	}

	void search_page::update(double dt)
	{
		m_scroll = approach(m_scroll, m_scroll_target, dt, 12.0);
		m_selection_time += dt;
		m_grid.update(dt);
	}

	void search_page::paint(QPainter& p, const QSizeF& size)
	{
		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		const qreal width = size.width() - 2 * metrics::margin;
		const qreal title_y = 96.0;

		const QFont title_font = make_font(40, QFont::Bold);
		p.setFont(title_font);
		draw_text_shadowed(p, QRectF(metrics::margin, title_y, width, 56), Qt::AlignLeft | Qt::AlignVCenter,
			elide_text(p, title_font, QCoreApplication::translate("bpm", "Search: \"%0\"").arg(m_query), width), colors::text);

		const usz count = m_grid.games().size();
		p.setFont(make_font(22, QFont::DemiBold));
		draw_text_shadowed(p, QRectF(metrics::margin, title_y + 56, width, 34), Qt::AlignLeft | Qt::AlignVCenter,
			count == 1 ? QCoreApplication::translate("bpm", "1 game found") : QCoreApplication::translate("bpm", "%0 games found").arg(count), colors::text_dim);

		const qreal view_top = title_y + 110;
		const qreal view_bottom = size.height() - metrics::bottom_bar_height - 10.0;
		const qreal view_h = view_bottom - view_top;

		if (count == 0)
		{
			p.setFont(make_font(28));
			draw_text_shadowed(p, QRectF(0, view_top + 120, size.width(), 60), Qt::AlignCenter, QCoreApplication::translate("bpm", "No games match your search"), colors::text_dim);
			p.restore();
			return;
		}

		m_grid.layout(width);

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

		p.restore();
	}
}
