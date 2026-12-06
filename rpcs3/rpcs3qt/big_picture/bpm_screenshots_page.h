#pragma once

#include "bpm_page.h"

#include <QDateTime>
#include <QImage>
#include <QPixmap>

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace bpm
{
	struct screenshot_file
	{
		QString path;
		QDateTime time;
		std::string serial;
	};

	std::vector<screenshot_file> find_screenshots(const std::string& serial = {});

	std::unique_ptr<page> make_screenshot_viewer(window& win, std::vector<QString> paths, usz index, QString title);

	class screenshots_page : public page
	{
	public:
		explicit screenshots_page(window& win);
		~screenshots_page() override { *m_alive = false; }

		void on_enter() override;
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;
		qreal backdrop_dim() const override { return 0.6; }
		bool at_top() const override { return m_shown.empty() || m_selected < m_columns; }
		bool on_key(QKeyEvent* event) override;

	private:
		enum class sort_mode
		{
			newest,
			oldest,
			game_az,
			game_za,
			count
		};

		static QString sort_name(sort_mode mode);
		void reload();
		void apply_filter();
		void request_thumbnail(const QString& path);
		void open_game_filter();
		void select(s64 index);
		void toggle_mark();
		void delete_screenshots();
		QString game_name(const std::string& serial) const;

		std::vector<screenshot_file> m_all;
		std::vector<usz> m_shown;
		std::string m_filter;
		sort_mode m_sort = sort_mode::newest;

		std::set<QString> m_marked;
		std::map<QString, QPixmap> m_thumbs;
		std::set<QString> m_requested;
		std::vector<QString> m_queue;
		usz m_pending = 0;

		usz m_selected = 0;
		usz m_columns = 4;
		std::vector<qreal> m_focus;
		qreal m_scroll = 0.0;
		qreal m_scroll_target = 0.0;
		bool m_loading = false;
		bool m_loaded = false;
		u32 m_generation = 0;
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
	};
}
