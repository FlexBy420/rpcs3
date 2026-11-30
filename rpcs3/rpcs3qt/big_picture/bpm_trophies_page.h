#pragma once

#include "bpm_page.h"
#include "bpm_game_library.h"

#include <QImage>
#include <QDateTime>

#include <array>

#include <memory>
#include <vector>

namespace bpm
{
	struct trophy_entry
	{
		int id = 0;
		QString name;
		QString detail;
		char grade = 'B'; // B, S, G, P
		bool hidden = false;
		bool unlocked = false;
		QDateTime time;
		QString icon_path;
		QString group;        // Trophy set (DLC). Empty for the base game.
		QString group_detail;
	};

	struct trophy_game
	{
		std::string communication_id;
		QString name;
		QImage icon;
		u32 total = 0;
		u32 unlocked = 0;
		std::array<u32, 4> grade_total{};    // Platinum, gold, silver, bronze
		std::array<u32, 4> grade_unlocked{};
		QDateTime last_unlock;
		std::vector<trophy_entry> trophies;
		bool has_groups = false; // Some trophies belong to DLC
	};

	std::shared_ptr<trophy_game> load_trophy_game(const std::string& trophy_dir, const std::string& name);
	std::shared_ptr<trophy_game> load_trophy_game_of(const GameInfo& info, const std::string& user);
	bool init_trophy_vfs();

	class trophies_page : public page
	{
	public:
		explicit trophies_page(window& win);

		void on_enter() override;
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;
		qreal backdrop_dim() const override { return 0.6; }
		void on_library_changed() override;
		bool at_top() const override { return m_selected == 0; }

	private:
		enum class sort_mode
		{
			last_earned,
			name,
			progress,
			earned,
			count
		};

		void reload();
		void sort();
		void open_options();
		QString sort_name() const;

		std::vector<std::shared_ptr<trophy_game>> m_games;
		sort_mode m_sort = sort_mode::last_earned;
		bool m_loading = false;
		bool m_loaded = false;
		u32 m_generation = 0;
		std::string m_user;

		usz m_selected = 0;
		qreal m_scroll = 0.0;
		qreal m_scroll_target = 0.0;
	};

	// All trophies of one game
	class trophy_list_page : public page
	{
	public:
		trophy_list_page(window& win, std::shared_ptr<trophy_game> game);

		void on_enter() override;
		void on_language_changed() override;
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;
		qreal backdrop_dim() const override { return 0.65; }

		enum class sort_mode
		{
			standard,
			id,
			name,
			grade,
			earned,
			time,
			group,
			count
		};

	private:
		void load_icons();
		void reload_game();
		void apply(bool keep_position = false);
		void open_options();
		QString sort_name() const;

		std::shared_ptr<trophy_game> m_game;
		std::vector<QImage> m_icons;
		std::vector<usz> m_order;
		usz m_selected = 0;
		qreal m_scroll = 0.0;
		qreal m_scroll_target = 0.0;
		bool m_reveal_hidden = false;
		bool m_entered = false;
		double m_selection_time = 0.0;

		sort_mode m_sort = sort_mode::standard;
		bool m_descending = false;

		bool m_show_locked = true;
		bool m_show_unlocked = true;
		bool m_show_hidden = false;
		std::array<bool, 4> m_show_grade{ true, true, true, true }; // Platinum, gold, silver, bronze
	};
}
