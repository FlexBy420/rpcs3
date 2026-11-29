#pragma once

#include "bpm_page.h"

#include <memory>

namespace bpm
{
	std::unique_ptr<page> make_users_page(window& win);
	std::unique_ptr<page> make_avatar_page(window& win, const std::string& user_id);
}
