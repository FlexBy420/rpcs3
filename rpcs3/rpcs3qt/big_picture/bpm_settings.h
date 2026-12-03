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
		inline const gui_save trophies_sort  = gui_save(section, "trophiesSort",   0);
		inline const gui_save trophy_list_sort = gui_save(section, "trophyListSort", 0);
		inline const gui_save trophy_list_descending = gui_save(section, "trophyListDescending", false);
		inline const gui_save collections    = gui_save(section, "collections",    QString()); // JSON: { "name": ["SERIAL", ...] }
		inline const gui_save download_covers = gui_save(section, "downloadCovers", true);

		// Scale of the interface in percent
		inline const gui_save ui_scale       = gui_save(section, "uiScale",        100);
		inline constexpr int ui_scale_min = 50;
		inline constexpr int ui_scale_max = 200;

		inline const gui_save date_format    = gui_save(section, "dateFormat",     1);
		inline const gui_save time_format    = gui_save(section, "timeFormat",     0);
	}
}
