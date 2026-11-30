#include "stdafx.h"
#include "bpm_screenshots_page.h"
#include "bpm_dialog.h"
#include "bpm_main_page.h"
#include "bpm_settings.h"
#include "bpm_window.h"

#include "rpcs3qt/gui_settings.h"

#include "Emu/system_utils.hpp"

#include <QCoreApplication>
#include <QDirIterator>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QtConcurrent>

#include <algorithm>

namespace bpm
{
	static constexpr qreal header_y = main_page::content_top + 4.0;
	static constexpr qreal header_h = 44.0;
	static constexpr qreal grid_top = header_y + header_h + 30.0;
	static constexpr qreal tile_gap = 26.0;
	static constexpr qreal label_h = 58.0;
	static constexpr usz max_pending = 3;

	std::vector<screenshot_file> find_screenshots(const std::string& serial)
	{
		const std::string base = rpcs3::utils::get_screenshots_dir();
		const QString root = QString::fromStdString(serial.empty() ? base : rpcs3::utils::get_screenshots_dir(serial));
		const QString base_dir = QString::fromStdString(base);

		std::vector<screenshot_file> result;

		QDirIterator it(root, { QStringLiteral("*.png"), QStringLiteral("*.jpg"), QStringLiteral("*.jpeg") }, QDir::Files, QDirIterator::Subdirectories);

		while (it.hasNext())
		{
			it.next();
			const QFileInfo info = it.fileInfo();

			screenshot_file file;
			file.path = info.absoluteFilePath();
			file.time = info.lastModified();

			if (serial.empty())
			{
				const QString relative = QDir(base_dir).relativeFilePath(file.path);
				const qsizetype slash = relative.indexOf('/');
				file.serial = slash > 0 ? relative.left(slash).toStdString() : std::string();
			}
			else
			{
				file.serial = serial;
			}

			result.push_back(std::move(file));
		}

		std::stable_sort(result.begin(), result.end(), [](const screenshot_file& a, const screenshot_file& b) { return a.time > b.time; });
		return result;
	}

	static QImage load_scaled(const QString& path, int height)
	{
		QImageReader reader(path);
		reader.setAutoTransform(true);

		if (const QSize size = reader.size(); size.isValid() && size.height() > height)
		{
			reader.setScaledSize(QSize(std::max(1, size.width() * height / size.height()), height));
		}

		return reader.read();
	}

	class screenshot_viewer_page : public page
	{
	public:
		screenshot_viewer_page(window& win, std::vector<QString> paths, usz index, QString title)
			: page(win)
			, m_paths(std::move(paths))
			, m_index(std::min(index, m_paths.empty() ? 0 : m_paths.size() - 1))
			, m_title(std::move(title))
		{
			request();
		}

		~screenshot_viewer_page() override { *m_alive = false; }

		void update(double dt) override
		{
			m_anim = approach(m_anim, 1.0, dt, 10.0);
			m_image_fade = approach(m_image_fade, 1.0, dt, 14.0);
		}

		void paint(QPainter& p, const QSizeF& size) override
		{
			p.save();
			p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, static_cast<int>(235 * ease_out_cubic(m_anim))));
			p.setOpacity(p.opacity() * ease_out_cubic(m_anim));
			p.setRenderHint(QPainter::SmoothPixmapTransform, true);

			const QRectF area(metrics::margin, metrics::top_bar_height + 50, size.width() - 2 * metrics::margin, size.height() - metrics::top_bar_height - 50 - metrics::bottom_bar_height - 20);

			if (!m_image.isNull())
			{
				p.save();
				p.setOpacity(p.opacity() * (m_image_index == m_index ? m_image_fade : 0.5));
				draw_pixmap_contain(p, area, m_image);
				p.restore();
			}
			else if (!m_loading)
			{
				p.setFont(make_font(26));
				draw_text_shadowed(p, area, Qt::AlignCenter, QCoreApplication::translate("bpm", "The screenshot could not be loaded."), colors::text_dim);
			}

			const QFont title_font = make_font(26, QFont::DemiBold);
			const qreal w = size.width() - 2 * metrics::margin;
			p.setFont(title_font);
			draw_text_shadowed(p, QRectF(metrics::margin, metrics::top_bar_height, w, 40), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, title_font, m_title, w * 0.6), colors::text);

			QString info = QStringLiteral("%0 / %1").arg(m_index + 1).arg(m_paths.size());

			if (m_image_index == m_index && m_time.isValid())
			{
				info = format_date_time(m_time) + QStringLiteral("  |  ") + info;
			}

			p.setFont(make_font(21, QFont::DemiBold));
			draw_text_shadowed(p, QRectF(metrics::margin, metrics::top_bar_height, w, 40), Qt::AlignRight | Qt::AlignVCenter, info, QColor(215, 222, 232));

			p.restore();
		}

		void on_button(button btn, bool /*is_repeat*/) override
		{
			switch (btn)
			{
			case button::left:
			case button::l1:
				if (m_index > 0)
				{
					m_index--;
					request();
					play_ui_sound(ui_sound::cursor);
				}
				break;
			case button::right:
			case button::r1:
				if (m_index + 1 < m_paths.size())
				{
					m_index++;
					request();
					play_ui_sound(ui_sound::cursor);
				}
				break;
			case button::cancel:
				m_window.pop_page();
				break;
			default:
				break;
			}
		}

		std::vector<hint> hints() const override
		{
			std::vector<hint> result;

			if (m_paths.size() > 1)
			{
				result.push_back({ button::left, QCoreApplication::translate("bpm", "Previous/Next") });
			}

			result.push_back({ button::cancel, QCoreApplication::translate("bpm", "Back") });
			return result;
		}

		qreal backdrop_dim() const override { return 0.9; }

	private:
		struct loaded
		{
			usz index = 0;
			QImage image;
			QDateTime time;
		};

		void request()
		{
			if (m_loading || m_index >= m_paths.size())
			{
				return;
			}

			m_loading = true;

			auto* watcher = new QFutureWatcher<loaded>(&m_window);
			QObject::connect(watcher, &QFutureWatcher<loaded>::finished, &m_window, [this, watcher, alive = m_alive]()
			{
				watcher->deleteLater();

				if (!*alive)
				{
					return;
				}

				loaded result = watcher->result();
				m_loading = false;
				m_image = QPixmap::fromImage(std::move(result.image));
				m_image_index = result.index;
				m_time = result.time;
				m_image_fade = 0.4;

				if (m_image_index != m_index)
				{
					request();
				}
			});

			watcher->setFuture(QtConcurrent::run([index = m_index, path = m_paths[m_index]]()
			{
				return loaded{ index, load_scaled(path, 1080), QFileInfo(path).lastModified() };
			}));
		}

		std::vector<QString> m_paths;
		usz m_index = 0;
		QString m_title;
		QPixmap m_image;
		usz m_image_index = umax;
		QDateTime m_time;
		bool m_loading = false;
		qreal m_anim = 0.0;
		qreal m_image_fade = 1.0;
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
	};

	std::unique_ptr<page> make_screenshot_viewer(window& win, std::vector<QString> paths, usz index, QString title)
	{
		return std::make_unique<screenshot_viewer_page>(win, std::move(paths), index, std::move(title));
	}

	screenshots_page::screenshots_page(window& win)
		: page(win)
	{
		m_sort = static_cast<sort_mode>(std::clamp(m_window.get_gui_settings()->GetValue(settings::screenshots_sort).toInt(), 0, static_cast<int>(sort_mode::count) - 1));
	}

	void screenshots_page::on_enter()
	{
		reload();
	}

	void screenshots_page::reload()
	{
		m_loading = true;
		const u32 generation = ++m_generation;

		using result_t = std::vector<screenshot_file>;

		auto* watcher = new QFutureWatcher<result_t>(&m_window);
		QObject::connect(watcher, &QFutureWatcher<result_t>::finished, &m_window, [this, watcher, generation, alive = m_alive]()
		{
			watcher->deleteLater();

			if (!*alive || generation != m_generation)
			{
				return;
			}

			const QString selected = m_selected < m_shown.size() ? m_all[m_shown[m_selected]].path : QString();

			m_all = watcher->result();
			m_loading = false;
			m_loaded = true;
			apply_filter();

			for (usz i = 0; i < m_shown.size(); i++)
			{
				if (m_all[m_shown[i]].path == selected)
				{
					m_selected = i;
					break;
				}
			}
		});

		watcher->setFuture(QtConcurrent::run([]() { return find_screenshots(); }));
	}

	QString screenshots_page::sort_name(sort_mode mode)
	{
		switch (mode)
		{
		case sort_mode::newest: return QCoreApplication::translate("bpm", "Newest");
		case sort_mode::oldest: return QCoreApplication::translate("bpm", "Oldest");
		case sort_mode::game_az: return QCoreApplication::translate("bpm", "Game (A-Z)");
		case sort_mode::game_za: return QCoreApplication::translate("bpm", "Game (Z-A)");
		case sort_mode::count: break;
		}
		return {};
	}

	void screenshots_page::apply_filter()
	{
		m_shown.clear();

		for (usz i = 0; i < m_all.size(); i++)
		{
			if (m_filter.empty() || m_all[i].serial == m_filter)
			{
				m_shown.push_back(i);
			}
		}

		std::map<std::string, QString> names;

		if (m_sort == sort_mode::game_az || m_sort == sort_mode::game_za)
		{
			for (usz index : m_shown)
			{
				if (!names.contains(m_all[index].serial))
				{
					names[m_all[index].serial] = game_name(m_all[index].serial);
				}
			}
		}

		std::stable_sort(m_shown.begin(), m_shown.end(), [&](usz a, usz b)
		{
			const screenshot_file& fa = m_all[a];
			const screenshot_file& fb = m_all[b];

			switch (m_sort)
			{
			case sort_mode::oldest:
				return fa.time < fb.time;
			case sort_mode::game_az:
			case sort_mode::game_za:
				if (const int c = names[fa.serial].compare(names[fb.serial], Qt::CaseInsensitive); c != 0)
				{
					return m_sort == sort_mode::game_az ? c < 0 : c > 0;
				}
				return fa.time > fb.time;
			case sort_mode::newest:
			case sort_mode::count:
				break;
			}

			return fa.time > fb.time;
		});

		m_selected = m_shown.empty() ? 0 : std::min(m_selected, m_shown.size() - 1);
		m_focus.assign(m_shown.size(), 0.0);
	}

	QString screenshots_page::game_name(const std::string& serial) const
	{
		const QString qserial = QString::fromStdString(serial);
		game_library& lib = m_window.library();

		for (const std::vector<game_ptr>* list : { &lib.all(), &lib.hidden() })
		{
			for (const game_ptr& game : *list)
			{
				if (game->serial == qserial)
				{
					return game->title;
				}
			}
		}

		return qserial.isEmpty() ? QCoreApplication::translate("bpm", "Unknown") : qserial;
	}

	void screenshots_page::request_thumbnail(const QString& path)
	{
		if (m_requested.contains(path))
		{
			return;
		}

		m_requested.insert(path);
		m_queue.push_back(path);
	}

	void screenshots_page::update(double dt)
	{
		m_scroll = approach(m_scroll, m_scroll_target, dt, 12.0);

		for (usz i = 0; i < m_focus.size(); i++)
		{
			m_focus[i] = approach(m_focus[i], i == m_selected ? 1.0 : 0.0, dt, 18.0);
		}

		while (m_pending < max_pending && !m_queue.empty())
		{
			const QString path = m_queue.front();
			m_queue.erase(m_queue.begin());
			m_pending++;

			auto* watcher = new QFutureWatcher<QImage>(&m_window);
			QObject::connect(watcher, &QFutureWatcher<QImage>::finished, &m_window, [this, watcher, path, alive = m_alive]()
			{
				watcher->deleteLater();

				if (*alive)
				{
					m_pending--;
					m_thumbs[path] = QPixmap::fromImage(watcher->result());
				}
			});

			watcher->setFuture(QtConcurrent::run([path]() { return load_scaled(path, 270); }));
		}
	}

	void screenshots_page::select(s64 index)
	{
		if (m_shown.empty())
		{
			return;
		}

		const usz new_index = static_cast<usz>(std::clamp<s64>(index, 0, static_cast<s64>(m_shown.size()) - 1));

		if (new_index != m_selected)
		{
			m_selected = new_index;
			play_ui_sound(ui_sound::cursor);
		}
	}

	void screenshots_page::open_game_filter()
	{
		std::map<std::string, usz> counts;

		for (const screenshot_file& file : m_all)
		{
			counts[file.serial]++;
		}

		struct entry
		{
			std::string serial;
			QString name;
			usz count;
		};

		std::vector<entry> games;

		for (const auto& [serial, count] : counts)
		{
			games.push_back({ serial, game_name(serial), count });
		}

		std::sort(games.begin(), games.end(), [](const entry& a, const entry& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });

		std::vector<QString> texts{ QCoreApplication::translate("bpm", "All Games (%0)").arg(m_all.size()) };
		int current = 0;

		for (usz i = 0; i < games.size(); i++)
		{
			texts.push_back(QStringLiteral("%0 (%1)").arg(games[i].name).arg(games[i].count));

			if (games[i].serial == m_filter)
			{
				current = static_cast<int>(i + 1);
			}
		}

		m_window.push_page(std::make_unique<choice_dialog>(m_window, QCoreApplication::translate("bpm", "Show Screenshots Of"), std::move(texts), current, [this, games, alive = m_alive](int index)
		{
			if (!*alive || index < 0)
			{
				return;
			}

			m_filter = index == 0 || static_cast<usz>(index) > games.size() ? std::string() : games[index - 1].serial;
			m_selected = 0;
			m_scroll = m_scroll_target = 0.0;
			apply_filter();
		}));
	}

	void screenshots_page::on_button(button btn, bool is_repeat)
	{
		const s64 sel = static_cast<s64>(m_selected);
		const s64 cols = static_cast<s64>(std::max<usz>(1, m_columns));

		switch (btn)
		{
		case button::left: if (m_selected % m_columns) select(sel - 1); break;
		case button::right: if ((m_selected + 1) % m_columns) select(sel + 1); break;
		case button::up: select(sel - cols); break;
		case button::down: select(sel + cols); break;
		case button::l2: select(sel - cols * 3); break;
		case button::r2: select(sel + cols * 3); break;
		case button::square:
			if (!is_repeat)
			{
				play_ui_sound(ui_sound::accept);
				open_game_filter();
			}
			break;
		case button::triangle:
			if (!is_repeat)
			{
				m_sort = static_cast<sort_mode>((static_cast<int>(m_sort) + 1) % static_cast<int>(sort_mode::count));
				m_window.get_gui_settings()->SetValue(settings::screenshots_sort, static_cast<int>(m_sort));
				apply_filter();
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::confirm:
			if (!is_repeat && m_selected < m_shown.size())
			{
				std::vector<QString> paths;

				for (usz index : m_shown)
				{
					paths.push_back(m_all[index].path);
				}

				play_ui_sound(ui_sound::accept);
				m_window.push_page(make_screenshot_viewer(m_window, std::move(paths), m_selected, m_filter.empty() ? QCoreApplication::translate("bpm", "Screenshots") : game_name(m_filter)));
			}
			break;
		default:
			break;
		}
	}

	std::vector<hint> screenshots_page::hints() const
	{
		std::vector<hint> result{ { button::square, QCoreApplication::translate("bpm", "Game") }, { button::triangle, QCoreApplication::translate("bpm", "Sort: %0").arg(sort_name(m_sort)) } };

		if (!m_shown.empty())
		{
			result.push_back({ button::confirm, QCoreApplication::translate("bpm", "View") });
		}

		return result;
	}

	void screenshots_page::paint(QPainter& p, const QSizeF& size)
	{
		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);

		{
			const QFont chip_font = make_font(21, QFont::Bold, 1.0);
			qreal x = metrics::margin;

			const qreal glyph_w = button_glyph_width(button::square, 30);
			draw_button_glyph(p, button::square, QPointF(x + glyph_w / 2, header_y + header_h / 2), 30);
			x += glyph_w + 12;

			const QString text = QStringLiteral("%0  %1").arg((m_filter.empty() ? QCoreApplication::translate("bpm", "All Games") : game_name(m_filter)).toUpper()).arg(m_shown.size());
			const qreal w = std::min(text_width(p, chip_font, text) + 40, size.width() - x - metrics::margin);
			const QRectF rect(x, header_y, w, header_h);
			const QColor fg = draw_button_plate(p, rect, 1.0, button_style::normal, header_h / 2);
			p.setPen(fg);
			p.setFont(chip_font);
			p.drawText(rect, Qt::AlignCenter | Qt::TextDontClip, elide_text(p, chip_font, text, w - 40));
		}

		if (m_shown.empty())
		{
			p.setFont(make_font(28));
			draw_text_shadowed(p, QRectF(0, grid_top + 120, size.width(), 60), Qt::AlignCenter,
				m_loading && !m_loaded ? QCoreApplication::translate("bpm", "Loading screenshots...") : QCoreApplication::translate("bpm", "No screenshots yet. Take one from the home menu while playing."), colors::text_dim);
			p.restore();
			return;
		}

		const qreal width = size.width() - 2 * metrics::margin;
		m_columns = 4;
		const qreal tile_w = (width - (m_columns - 1) * tile_gap) / m_columns;
		const qreal tile_h = tile_w * 9.0 / 16.0;
		const qreal pitch = tile_h + label_h + tile_gap;
		const qreal view_bottom = size.height() - metrics::bottom_bar_height - 10.0;
		const qreal view_h = view_bottom - grid_top;
		const usz rows = (m_shown.size() + m_columns - 1) / m_columns;

		{
			const qreal row_y = static_cast<qreal>(m_selected / m_columns) * pitch;
			qreal target = m_scroll_target;
			if (row_y - target < pitch * 0.2) target = row_y - pitch * 0.2;
			if (row_y + pitch - target > view_h) target = row_y + pitch - view_h;
			m_scroll_target = std::clamp(target, 0.0, std::max(0.0, rows * pitch - view_h + 20.0));
		}

		p.save();
		p.setClipRect(QRectF(0, grid_top - 20, size.width(), view_h + 20));

		const QFont name_font = make_font(19, QFont::DemiBold);
		const QFont date_font = make_font(16);

		for (usz i = 0; i < m_shown.size(); i++)
		{
			const usz row = i / m_columns;
			const usz col = i % m_columns;
			const qreal y = grid_top + 10 + row * pitch - m_scroll;

			if (y + pitch < grid_top - 40 || y > view_bottom + 40)
			{
				continue;
			}

			const screenshot_file& file = m_all[m_shown[i]];
			const qreal focus = i < m_focus.size() ? m_focus[i] : 0.0;
			const qreal grow = 10.0 * focus;
			const qreal x = metrics::margin + col * (tile_w + tile_gap);
			const QRectF rect(x - grow / 2, y - grow / 2, tile_w + grow, tile_h + grow);

			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0, 0, 0, 120));
			p.drawRoundedRect(rect.translated(0, 4), 10, 10);

			QPainterPath clip;
			clip.addRoundedRect(rect, 10, 10);
			p.save();
			p.setClipPath(clip, Qt::IntersectClip);
			p.fillRect(rect, colors::deep_midnight);

			if (const auto it = m_thumbs.find(file.path); it != m_thumbs.cend())
			{
				if (!it->second.isNull())
				{
					draw_pixmap_cover(p, rect, it->second);
				}
			}
			else
			{
				request_thumbnail(file.path);
			}

			p.restore();

			p.setPen(QPen(colors::plate_border, 1.5));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(rect, 10, 10);

			if (focus > 0.0)
			{
				QColor ring = colors::focus;
				ring.setAlphaF(static_cast<float>(focus));
				p.setPen(QPen(ring, 4.0));
				p.drawRoundedRect(rect.adjusted(-3, -3, 3, 3), 12, 12);
			}

			if (m_filter.empty())
			{
				p.setFont(name_font);
				draw_text_shadowed(p, QRectF(x, y + tile_h + 8, tile_w, 26), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, name_font, game_name(file.serial), tile_w), focus > 0.5 ? colors::text : QColor(215, 222, 232));
			}

			p.setFont(date_font);
			draw_text_shadowed(p, QRectF(x, y + tile_h + (m_filter.empty() ? 32 : 10), tile_w, 24), Qt::AlignLeft | Qt::AlignVCenter, format_date_time(file.time), colors::text_dim);
		}

		p.restore();
		p.restore();

		if (m_thumbs.size() > 96)
		{
			const usz first_row = static_cast<usz>(std::max(0.0, m_scroll / pitch));
			const usz keep_from = first_row > 6 ? (first_row - 6) * m_columns : 0;
			const usz keep_to = (first_row + 12) * m_columns;

			for (usz i = 0; i < m_shown.size(); i++)
			{
				if (i < keep_from || i >= keep_to)
				{
					const QString& path = m_all[m_shown[i]].path;

					if (m_thumbs.erase(path))
					{
						m_requested.erase(path);
					}
				}
			}
		}
	}
}
