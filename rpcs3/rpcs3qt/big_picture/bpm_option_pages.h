#pragma once

#include "bpm_page.h"

#include <memory>

namespace bpm
{
	std::unique_ptr<page> make_bpm_settings_page(window& win);

	enum class custom_config_source
	{
		existing_or_global,
		default_settings,
		database,
	};

	std::unique_ptr<page> make_settings_hub_page(window& win, const game_ptr& game, custom_config_source source = custom_config_source::existing_or_global);
	std::unique_ptr<page> make_game_options_page(window& win, const game_ptr& game);
	std::unique_ptr<page> make_patches_page(window& win, const game_ptr& game);
	std::unique_ptr<page> make_collections_page(window& win, const game_ptr& game);
}
