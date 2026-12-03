#pragma once

#include "bpm_settings.h"
#include "bpm_cover_database.h"
#include "rpcs3qt/gui_game_info.h"

#include <QDateTime>
#include <QObject>
#include <QPixmap>
#include <QString>
#include <QStringList>

#include <list>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

class game_list_frame;
class gui_settings;
class persistent_settings;

namespace bpm
{
	enum class game_category
	{
		hdd,
		disc,
		ps1,
		ps2,
		psp,
		home,
		media,
		os,
		other,
		count
	};

	// User provided artwork in <data>/covers/<SERIAL>/<name>.png|jpg|jpeg|webp
	enum class cover_side
	{
		front,
		back,
		spine,
		box_3d,
		background,
	};

	struct game_entry
	{
		game_info info;
		QString title;
		QString serial;
		game_category category = game_category::other;
		bool hidden = false;
		quint64 playtime_ms = 0;
		QDateTime last_played; // Invalid if never played

		// Newest compatible savestate (empty if there is none)
		std::string savestate;
		QDateTime savestate_time;

		// Artwork, loaded lazily
		QPixmap icon;     // ICON0.PNG
		QPixmap cover;    // Front cover
		QPixmap back;     // Back cover
		QPixmap cover_3d; // 3D box art
		bool icon_requested = false;
		bool icon_missing = false;
		bool cover_requested = false;
		bool back_requested = false;
		bool cover_3d_requested = false;
		bool cover_missing = false;
	};

	using game_ptr = std::shared_ptr<game_entry>;
	class game_library : public QObject
	{
		Q_OBJECT

	public:
		game_library(game_list_frame* game_list, std::shared_ptr<gui_settings> gui_settings, std::shared_ptr<persistent_settings> persistent_settings, QObject* parent = nullptr);
		~game_library() override;
		void reload();

		void refresh_stats();

		bool is_loading() const { return m_loading; }
		const std::vector<game_ptr>& recent() const { return m_recent; }
		const std::vector<game_ptr>& all() const { return m_all; }
		const std::vector<game_ptr>& hidden() const { return m_hidden; }

		void set_hidden(const game_ptr& game, bool hidden);

		static QString category_name(game_category category);
		static QString category_id(game_category category);

		game_ptr latest_savestate() const;
		game_ptr find(const std::string& path) const;
		game_list_frame* game_list() const { return m_game_list; }

		void set_art_mode(art_mode mode);
		art_mode get_art_mode() const { return m_art_mode; }
		qreal art_aspect() const;

		QPixmap art(const game_ptr& game, bool* is_fallback = nullptr);

		const QPixmap& icon(const game_ptr& game);
		const QPixmap& cover(const game_ptr& game);
		const QPixmap& back_cover(const game_ptr& game);
		QPixmap background(const game_ptr& game);

		static QString update_version(const game_ptr& game);
		static QString format_playtime(quint64 playtime_ms);
		static QString format_last_played(const QDateTime& last_played);
		static std::string user_cover_dir();

		static QString region_code(const QString& serial);
		static QString region_name(const QString& code);
		static bool supports_move(const game_ptr& game);

		static QImage badge_icon(const QString& name, const QColor& tint = QColor());

		void download_all_covers();
		bool is_downloading_covers() const { return m_download_all_running; }
		QString covers_download_status() const;

		// Picture of the game shown for a savestate
		static std::string savestate_preview_path(const std::string& savestate_path);

		// Looks for the newest savestate of every game again
		void scan_savestates();

		QStringList collections() const;
		std::vector<game_ptr> collection_games(const QString& name) const;

		bool in_collection(const QString& name, const game_ptr& game) const;
		void set_in_collection(const QString& name, const game_ptr& game, bool add);
		bool create_collection(const QString& name);
		void remove_collection(const QString& name);
		bool rename_collection(const QString& name, const QString& new_name);

	Q_SIGNALS:
		void games_changed();
		void artwork_loaded();
		void covers_download_finished(bool success, const QString& message);

	private:
		void sort();
		const QPixmap& cover_3d(const game_ptr& game);
		void load_cover(const game_ptr& game, cover_side side);

		void load_collections();
		void save_collections();

		void init_cover_database();
		void reset_covers(const game_ptr& game);
		bool auto_download_covers() const;
		void request_covers(const game_ptr& game, bool for_3d);
		void queue_all_covers();

		game_list_frame* m_game_list = nullptr;
		std::shared_ptr<gui_settings> m_gui_settings;
		std::shared_ptr<persistent_settings> m_persistent_settings;

		std::vector<game_ptr> m_all;
		std::vector<game_ptr> m_hidden;
		std::vector<game_ptr> m_recent;
		bool m_loading = true;

		art_mode m_art_mode = art_mode::icons;

		std::map<QString, QStringList> m_collections;

		static constexpr usz max_cached_backgrounds = 12;
		std::unordered_map<std::string, QPixmap> m_backgrounds;
		std::list<std::string> m_background_lru;
		std::unordered_map<std::string, bool> m_backgrounds_pending;

		u32 m_generation = 0;
		u32 m_savestate_generation = 0;

		std::unique_ptr<cover_database> m_covers;
		bool m_index_requested = false;
		bool m_download_all_pending = false;
		bool m_download_all_running = false;
	};
}
