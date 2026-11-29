#pragma once

#include "bpm_page.h"

#include <memory>

namespace bpm
{
	std::unique_ptr<page> make_pad_settings_page(window& win, const game_ptr& game);
}
