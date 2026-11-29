#pragma once

#include "bpm_page.h"

#include <memory>

namespace bpm
{
	std::unique_ptr<page> make_rpcn_page(window& win);
	std::unique_ptr<page> make_rpcn_friends_page(window& win);
}
