#pragma once

#include "rpcs3qt/gui_save.h"

namespace bpm
{
	enum class art_mode
	{
		icons = 0,     // ICON0.PNG
		covers = 1,    // Front covers (user provided)
		covers_3d = 2, // 3D box art (generated from the front cover unless a custom 3D cover exists)
	};

	enum class library_layout
	{
		grid = 0, // Steam like grid
		xmb = 1,  // Vertical column like the XMB
		list = 2, // Compact list with details
		count
	};

	enum class screenshot_zoom_input
	{
		right_stick = 0,
		left_stick = 1,
		triggers = 2,
		count
	};

	enum class detail_tag
	{
		compatibility,
		update,
		region,
		move,
		serial,
		version,
		category,
		iso,
		custom_config,
		custom_pad_config,
		collections,
		count
	};

	inline QString detail_tag_key(detail_tag tag)
	{
		switch (tag)
		{
		case detail_tag::compatibility: return QStringLiteral("compatibility");
		case detail_tag::update: return QStringLiteral("update");
		case detail_tag::region: return QStringLiteral("region");
		case detail_tag::move: return QStringLiteral("move");
		case detail_tag::serial: return QStringLiteral("serial");
		case detail_tag::version: return QStringLiteral("version");
		case detail_tag::category: return QStringLiteral("category");
		case detail_tag::iso: return QStringLiteral("iso");
		case detail_tag::custom_config: return QStringLiteral("customConfig");
		case detail_tag::custom_pad_config: return QStringLiteral("customPadConfig");
		case detail_tag::collections: return QStringLiteral("collections");
		case detail_tag::count: break;
		}
		return {};
	}

	namespace settings
	{
		inline const QString section = QStringLiteral("BigPicture");

		inline const gui_save screen         = gui_save(section, "screen",         QString());
		inline const gui_save art            = gui_save(section, "artMode",        static_cast<int>(art_mode::icons));
		inline const gui_save play_intro     = gui_save(section, "playIntro",      true);
		inline const gui_save play_movies    = gui_save(section, "playMovies",     true);
		inline const gui_save play_music     = gui_save(section, "playMusic",      true);
		inline const gui_save media_fade_in  = gui_save(section, "mediaFadeIn",    true);
		inline const gui_save ui_sounds      = gui_save(section, "uiSounds",       true);
		inline const gui_save precompile     = gui_save(section, "precompileBeforeLaunch", true);
		inline const gui_save embed_game     = gui_save(section, "embedGame",      true);
		inline const gui_save library_filter = gui_save(section, "libraryFilter",  QString());
		inline const gui_save library_hidden_categories = gui_save(section, "libraryHiddenCategories", QStringList());
		inline const gui_save library_sort   = gui_save(section, "librarySort",    0);
		inline const gui_save library_layout = gui_save(section, "libraryLayout",  static_cast<int>(library_layout::grid));
		inline const gui_save screenshots_sort = gui_save(section, "screenshotsSort", 0);
		inline const gui_save screenshot_zoom = gui_save(section, "screenshotZoom", static_cast<int>(screenshot_zoom_input::right_stick));
		inline const gui_save trophies_sort  = gui_save(section, "trophiesSort",   0);
		inline const gui_save trophy_list_sort = gui_save(section, "trophyListSort", 0);
		inline const gui_save trophy_list_descending = gui_save(section, "trophyListDescending", false);
		inline const gui_save collections    = gui_save(section, "collections",    QString()); // JSON: { "name": ["SERIAL", ...] }
		inline const gui_save download_covers = gui_save(section, "downloadCovers", true);
		inline const gui_save details_hidden_tags = gui_save(section, "detailsHiddenTags", QStringList{ QStringLiteral("region") });

		// Scale of the interface in percent
		inline const gui_save ui_scale       = gui_save(section, "uiScale",        100);
		inline constexpr int ui_scale_min = 50;
		inline constexpr int ui_scale_max = 200;

		inline const gui_save date_format    = gui_save(section, "dateFormat",     1);
		inline const gui_save time_format    = gui_save(section, "timeFormat",     0);
	}
}
