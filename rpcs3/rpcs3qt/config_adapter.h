#pragma once

#include "emu_settings_type.h"
#include "util/yaml.hpp"
#include "Utilities/Config.h"

// Helper methods to interact with YAML and the config settings.
namespace cfg_adapter
{
	YAML::Node get_node(const YAML::Node& node, const cfg_location::const_iterator begin, const cfg_location::const_iterator end);

	/** Syntactic sugar to get a setting at a given config location. */
	YAML::Node get_node(const YAML::Node& node, const cfg_location& location);

	/** Returns possible options for values for some particular setting.*/
	std::vector<std::string> get_options(const cfg_location& location);

	/** Returns dynamic property for some particular setting.*/
	bool get_is_dynamic(emu_settings_type type);

	/** Returns the type of the config entry of a setting.*/
	cfg::type get_type(emu_settings_type type);

	/** Returns the string for a given setting.*/
	std::string get_setting_name(emu_settings_type type);
}
