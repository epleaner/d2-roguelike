#include "Config.h"
#include "BH.h"
#include <algorithm>
#include <sstream>


using json = nlohmann::ordered_json;


int Config::GetInt(json::json_pointer sectionKey, std::string key, SettingsInt def)
{
	int val = def.defValue;
	int min = def.minValue ? def.minValue : INT_MIN;
	int max = def.maxValue ? def.maxValue : INT_MAX;
	if (App.jsonConfig.contains(sectionKey) && App.jsonConfig[sectionKey].contains(key))
	{
		try
		{
			val = App.jsonConfig[sectionKey][key].template get<int>();
		}
		catch (const std::exception& e)
		{
			// Handle conversion error here
			//error_log("Error converting int config key '%s' in section '%s', check your values! Exception: %s", key.c_str(), sectionKey.c_str(), e.what());
		}
	}

	if (min != INT_MIN && val < min)
	{
		val = min;
	}

	if (max != INT_MAX && val > max)
	{
		val = max;
	}

	return val;
}

float Config::GetFloat(json::json_pointer sectionKey, std::string key, SettingsFloat def)
{
	float val = def.defValue;
	float min = def.minValue;
	float max = def.maxValue;
	if (App.jsonConfig.contains(sectionKey) && App.jsonConfig[sectionKey].contains(key))
	{
		try
		{
			val = App.jsonConfig[sectionKey][key].template get<float>();
		}
		catch (const std::exception& e)
		{
			// Handle conversion error here
			//error_log("Error converting float config key '%s' in section '%s', check your values! Exception: %s", key.c_str(), sectionKey.c_str(), e.what());
		}
	}

	if (val < min)
	{
		val = min;
	}

	if (val > max)
	{
		val = max;
	}

	return val;
}

bool Config::GetBool(json::json_pointer sectionKey, std::string key, SettingsBool def)
{
	bool val = def.defValue;
	if (App.jsonConfig.contains(sectionKey) && App.jsonConfig[sectionKey].contains(key))
	{
		try
		{
			val = App.jsonConfig[sectionKey][key].template get<bool>();
		}
		catch (const std::exception& e)
		{
			// Handle conversion error here
			//error_log("Error converting bool config key '%s' in section '%s', check your values! Exception: %s", key.c_str(), sectionKey.c_str(), e.what());
		}
	}
	return val;
}

std::string Config::GetString(json::json_pointer sectionKey, std::string key, SettingsString def)
{
	std::string val = def.defValue;
	if (App.jsonConfig.contains(sectionKey) && App.jsonConfig[sectionKey].contains(key))
	{
		try
		{
			val = App.jsonConfig[sectionKey][key].template get<std::string>();

		}
		catch (const std::exception& e)
		{
			// Handle conversion error here
			//error_log("Error converting string config key '%s' in section '%s', check your values! Exception: %s", key.c_str(), sectionKey.c_str(), e.what());
		}
	}
	return val;
}

Toggle Config::GetToggle(json::json_pointer sectionKey, std::string key, SettingsToggle def)
{
	Toggle ret;
	ret.isEnabled = def.defToggle.isEnabled;
	ret.hotkey = def.defToggle.hotkey;
	if (App.jsonConfig.contains(sectionKey) && App.jsonConfig[sectionKey].contains(key))
	{
		if (App.jsonConfig[sectionKey][key].contains("enabled") && App.jsonConfig[sectionKey][key]["enabled"].is_boolean())
		{
			ret.isEnabled = App.jsonConfig[sectionKey][key]["enabled"].template get<bool>();
		}

		if (App.jsonConfig[sectionKey][key].contains("hotkey") && App.jsonConfig[sectionKey][key]["hotkey"].is_string())
		{
			ret.hotkey = GetKeyCode(App.jsonConfig[sectionKey][key]["hotkey"].template get<std::string>().c_str()).value;
		}
	}
	return ret;
}

unsigned int Config::GetKey(json::json_pointer sectionKey, std::string key, SettingsKey def)
{
	unsigned int val = def.defHotkey;
	if (App.jsonConfig.contains(sectionKey) && App.jsonConfig[sectionKey].contains(key))
	{
		if (App.jsonConfig[sectionKey][key].is_string())
			val = GetKeyCode(App.jsonConfig[sectionKey][key].template get<std::string>().c_str()).value;
	}

	return val;
}

std::vector<std::string> Config::GetArray(json::json_pointer sectionKey, std::string key, SettingsArray def)
{
	std::vector<std::string> val = def.defValues;
	if (App.jsonConfig.contains(sectionKey) && App.jsonConfig[sectionKey].contains(key))
	{
		const auto& items = App.jsonConfig[sectionKey][key];
		if (items.is_array() && std::all_of(items.begin(), items.end(), [](const auto& item) { return item.is_string(); }))
			val = items.get<std::vector<std::string>>();
	}
	return val;
}

std::map<std::string, std::string> Config::GetAssoc(json::json_pointer sectionKey, std::string key, SettingsAssoc def)
{
	std::map<std::string, std::string> val = def.defValues;
	if (App.jsonConfig.contains(sectionKey) && App.jsonConfig[sectionKey].contains(key)) {
		const auto& values = App.jsonConfig[sectionKey][key];
		if (values.is_object()) {
			for (const auto& [id, value] : values.items())
				if (value.is_string() && (key == "mustache_format" ||
					(id.size() <= 5 && id.find_first_not_of("0123456789") == string::npos && !id.empty())))
					val[id] = value.get<string>();
		}
	}
	return val;
}

// BH.json is shared with PD2. Persist only the fields owned by the display
// controls, preserving unrecognized settings and never replacing a corrupt file.
static bool writableConfig;
void Config::SaveConfig()
{
    if (!writableConfig) return;
    auto& game = App.jsonConfig["game"];
    game["experience_meter"] = App.game.experienceMeter.value;
    game["always_show_items"] = App.game.alwaysShowItems.value;
    auto& loot = App.jsonConfig["lootfilter"];
    loot["advanced_item_display"] = App.lootfilter.enableFilter.value;
    loot["filter_level"] = App.lootfilter.filterLevel.value;
    loot["last_filter_level"] = App.lootfilter.lastFilterLevel.value;
    loot["detailed_notifications"] = App.lootfilter.detailedNotifications.value;
    loot["show_iLvl"] = App.lootfilter.showIlvl.value;
    loot["always_show_stat_ranges"] = App.lootfilter.alwaysShowStatRanges.value;
    loot["drop_sounds"] = App.lootfilter.dropSounds.value;
    loot["hide_healing_potions"] = App.lootfilter.hideHealingPotions.value;
    loot["hide_mana_potions"] = App.lootfilter.hideManaPotions.value;
    loot["always_show_undiscovered"] = App.lootfilter.alwaysShowUndiscovered.value;
    loot["always_show_unowned"] = App.lootfilter.alwaysShowUnowned.value;
    const auto saveToggle = [](json& section, const char* key, const SettingsToggle& setting) {
        if (section.is_null() || section.is_object()) {
            auto& target = section[key];
            if (target.is_null() || target.is_object()) target["enabled"] = setting.toggle.isEnabled;
        }
    };
    saveToggle(loot, "allow_unknown_items", App.lootfilter.allowUnknownItems);
    auto& legacy = loot["legacy_settings"];
    saveToggle(legacy, "show_ethereal", App.legacy.showEthereal);
    saveToggle(legacy, "show_sockets", App.legacy.showSockets);
    saveToggle(legacy, "show_rune_numbers", App.legacy.showRuneNumbers);
    saveToggle(legacy, "alt_item_style", App.legacy.altItemStyle);
    saveToggle(legacy, "color_mod", App.legacy.colorMod);
    saveToggle(legacy, "shorten_item_names", App.legacy.shortenItemNames);
    saveToggle(legacy, "drop_notifications", App.legacy.dropNotifications);
    saveToggle(legacy, "close_notifications", App.legacy.closeNotifications);
    saveToggle(legacy, "verbose_notifications", App.legacy.verboseNotifications);
    saveToggle(App.jsonConfig["stash_export"], "include_equipment", App.stash.includeEquipment);
    saveToggle(App.jsonConfig["stash_export"], "export_on_menu", App.stash.exportOnMenu);
    App.jsonConfig["general"]["stats_on_right"] = App.general.statsOnRight.value;
    App.jsonConfig["screen_info"]["hide_game_password"] = App.screen.hideGamePassword.value;
    char temp[MAX_PATH];
    if (!GetTempFileNameA(BH::path.c_str(), "aby", 0, temp)) return;
    std::ofstream out(temp, std::ios::trunc);
    out << std::setw(4) << App.jsonConfig << '\n';
    out.close();
    if (!out || !MoveFileExA(temp, App.jsonFile.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        DeleteFileA(temp);
}

void Config::LoadConfig()
{
    std::ifstream file(App.jsonFile);
    auto config = file ? json::parse(file, nullptr, false) : json::object();
    writableConfig = config.is_object() && (file.is_open() || GetFileAttributesA(App.jsonFile.c_str()) == INVALID_FILE_ATTRIBUTES);
    for (const char* key : {"game", "lootfilter", "general", "screen_info"})
        if (config.contains(key) && !config[key].is_object()) writableConfig = false;
    if (!writableConfig) {
        OutputDebugStringA("Cannot load BH.json; preserving current display settings\n");
        return;
    }
    App.jsonConfig = std::move(config);
	// General settings
	App.general.statsOnRight.value = GetBool("/general"_json_pointer, "stats_on_right", App.general.statsOnRight);

	// Loot filter
	App.lootfilter.filterLevel.uValue = (unsigned int)GetInt("/lootfilter"_json_pointer, "filter_level", App.lootfilter.filterLevel);
	App.lootfilter.lastFilterLevel.uValue = (unsigned int)GetInt("/lootfilter"_json_pointer, "last_filter_level", App.lootfilter.lastFilterLevel);
	App.lootfilter.filterLevelIncrease.hotkey = GetKey("/lootfilter"_json_pointer, "filter_level_increase", App.lootfilter.filterLevelIncrease);
	App.lootfilter.filterLevelDecrease.hotkey = GetKey("/lootfilter"_json_pointer, "filter_level_decrease", App.lootfilter.filterLevelDecrease);
	App.lootfilter.filterLevelPrevious.hotkey = GetKey("/lootfilter"_json_pointer, "filter_level_previous", App.lootfilter.filterLevelPrevious);
	App.lootfilter.enableFilter.value = GetBool("/lootfilter"_json_pointer, "advanced_item_display", App.lootfilter.enableFilter);
	App.lootfilter.showIlvl.value = GetBool("/lootfilter"_json_pointer, "show_iLvl", App.lootfilter.showIlvl);
	App.lootfilter.detailedNotifications.value = GetInt("/lootfilter"_json_pointer, "detailed_notifications", App.lootfilter.detailedNotifications);
	App.lootfilter.allowUnknownItems.toggle = GetToggle("/lootfilter"_json_pointer, "allow_unknown_items", App.lootfilter.allowUnknownItems);
	App.lootfilter.alwaysShowStatRanges.value = GetBool("/lootfilter"_json_pointer, "always_show_stat_ranges", App.lootfilter.alwaysShowStatRanges);
	App.lootfilter.dropSounds.value = GetBool("/lootfilter"_json_pointer, "drop_sounds", App.lootfilter.dropSounds);
	App.lootfilter.hideHealingPotions.value = GetBool("/lootfilter"_json_pointer, "hide_healing_potions", App.lootfilter.hideHealingPotions);
	App.lootfilter.hideManaPotions.value = GetBool("/lootfilter"_json_pointer, "hide_mana_potions", App.lootfilter.hideManaPotions);
	App.lootfilter.alwaysShowUndiscovered.value = GetBool("/lootfilter"_json_pointer, "always_show_undiscovered", App.lootfilter.alwaysShowUndiscovered);
	App.lootfilter.alwaysShowUnowned.value = GetBool("/lootfilter"_json_pointer, "always_show_unowned", App.lootfilter.alwaysShowUnowned);
	App.lootfilter.classSkillsList.values = GetAssoc("/lootfilter"_json_pointer, "class_skills_list", App.lootfilter.classSkillsList);
	App.lootfilter.tabSkillsList.values = GetAssoc("/lootfilter"_json_pointer, "tab_skills_list", App.lootfilter.tabSkillsList);

	// Legacy Loot filter (these "features" should just be removed entirely)
	App.legacy.showEthereal.toggle = GetToggle("/lootfilter/legacy_settings"_json_pointer, "show_ethereal", App.legacy.showEthereal);
	App.legacy.showSockets.toggle = GetToggle("/lootfilter/legacy_settings"_json_pointer, "show_sockets", App.legacy.showSockets);
	App.legacy.showRuneNumbers.toggle = GetToggle("/lootfilter/legacy_settings"_json_pointer, "show_rune_numbers", App.legacy.showRuneNumbers);
	App.legacy.altItemStyle.toggle = GetToggle("/lootfilter/legacy_settings"_json_pointer, "alt_item_style", App.legacy.altItemStyle);
	App.legacy.colorMod.toggle = GetToggle("/lootfilter/legacy_settings"_json_pointer, "color_mod", App.legacy.colorMod);
	App.legacy.shortenItemNames.toggle = GetToggle("/lootfilter/legacy_settings"_json_pointer, "shorten_item_names", App.legacy.shortenItemNames);
	App.legacy.dropNotifications.toggle = GetToggle("/lootfilter/legacy_settings"_json_pointer, "drop_notifications", App.legacy.dropNotifications);
	App.legacy.closeNotifications.toggle = GetToggle("/lootfilter/legacy_settings"_json_pointer, "close_notifications", App.legacy.closeNotifications);
	App.legacy.verboseNotifications.toggle = GetToggle("/lootfilter/legacy_settings"_json_pointer, "verbose_notifications", App.legacy.verboseNotifications);

	// Game settings
	App.game.experienceMeter.value = GetBool("/game"_json_pointer, "experience_meter", App.game.experienceMeter);
	App.game.alwaysShowItems.value = GetBool("/game"_json_pointer, "always_show_items", App.game.alwaysShowItems);

	// Party settings
	App.party.autoParty.toggle = GetToggle("/party"_json_pointer, "auto_party", App.party.autoParty);
	App.party.autoCorpseLoot.toggle = GetToggle("/party"_json_pointer, "auto_corpse_loot", App.party.autoCorpseLoot);

	// Screen Info
	App.screen.automapInfo.values = GetArray("/screen_info"_json_pointer, "automap_info", App.screen.automapInfo);
	App.screen.additionalStats.values = GetAssoc("/screen_info"_json_pointer, "additional_stats", App.screen.additionalStats);
	App.screen.hideGamePassword.value = GetBool("/screen_info"_json_pointer, "hide_game_password", App.screen.hideGamePassword);

	// Stash Export
	App.stash.includeEquipment.toggle = GetToggle("/stash_export"_json_pointer, "include_equipment", App.stash.includeEquipment);
	App.stash.exportOnMenu.toggle = GetToggle("/stash_export"_json_pointer, "export_on_menu", App.stash.exportOnMenu);
	App.stash.exportGear.hotkey = GetKey("/stash_export"_json_pointer, "export_gear", App.stash.exportGear);
	App.stash.mustacheDefault.value = GetString("/stash_export"_json_pointer, "mustache_default", App.stash.mustacheDefault);
	App.stash.mustacheOptions.values = GetArray("/stash_export"_json_pointer, "mustache_options", App.stash.mustacheOptions);
	App.stash.mustacheFormat.values = GetAssoc("/stash_export"_json_pointer, "mustache_format", App.stash.mustacheFormat);

	App.bhui.isMinimized.value = GetBool("/bh_ui"_json_pointer, "is_minimized", App.bhui.isMinimized);
	App.bhui.openedX.value = GetInt("/bh_ui"_json_pointer, "opened_x", App.bhui.openedX);
	App.bhui.openedY.value = GetInt("/bh_ui"_json_pointer, "opened_y", App.bhui.openedY);
	App.bhui.minimizedX.value = GetInt("/bh_ui"_json_pointer, "minimized_x", App.bhui.minimizedX);
	App.bhui.minimizedY.value = GetInt("/bh_ui"_json_pointer, "minimized_y", App.bhui.minimizedY);
	App.bhui.sizeX.value = GetInt("/bh_ui"_json_pointer, "size_x", App.bhui.sizeX);
	App.bhui.sizeY.value = GetInt("/bh_ui"_json_pointer, "size_y", App.bhui.sizeY);



	App.hotkeyToggles = {
		// General

		// Lootfilter
		&App.lootfilter.allowUnknownItems.toggle,
		// Legacy Lootfilter
		&App.legacy.showEthereal.toggle,
		&App.legacy.showSockets.toggle,
		&App.legacy.showRuneNumbers.toggle,
		&App.legacy.altItemStyle.toggle,
		&App.legacy.colorMod.toggle,
		&App.legacy.shortenItemNames.toggle,
		&App.legacy.verboseNotifications.toggle,
		&App.legacy.dropNotifications.toggle,
		&App.legacy.closeNotifications.toggle,
		// Game

		// Party
		&App.party.autoParty.toggle,
		&App.party.autoCorpseLoot.toggle,
		// Stash
		&App.stash.includeEquipment.toggle,
		&App.stash.exportOnMenu.toggle
	};
}


/* Parse()
Parse the configuration file and stores the results in a key->value pair.
Can be called multiple times so you can reload the configuration.
*/
bool Config::Parse()
{

	//If this is a config with a pre-set of values, can't parse!
	if (configName.length() == 0)
		return false;

	orderedKeyVals.clear();
	contents.clear();
	//Open the configuration file
	ifstream file(BH::path + configName);
	if (!file.is_open())
		return false;

	//Begin to loop the configuration file one line at a time.
	std::string line;
	int lineNo = 0;
	while (std::getline(file, line))
	{
		lineNo++;
		std::string comment;
		//Remove any comments from the config
		if (line.find("//") != string::npos)
		{
			comment = line.substr(line.find("//"));
			line = line.erase(line.find("//"));
		}

		//Insure we have something in the line now.
		if (line.length() == 0)
			continue;

		//Grab the Key and Value

		ConfigEntry entry;
		entry.line = lineNo;
		entry.key = Trim(line.substr(0, line.find_first_of(":")));
		entry.value = Trim(line.substr(line.find_first_of(":") + 1));

		entry.comment = line.substr(line.find_first_of(":") + 1, line.find(entry.value) - line.find_first_of(":") - 1);
		entry.pointer = NULL;

		//Store them!
		contents.insert(pair<string, ConfigEntry>(entry.key, entry));
		orderedKeyVals.push_back(pair<string, string>(entry.key, entry.value));
	}
	file.close();
	return true;
}

std::string Config::GetConfigName()
{
	return BH::path + configName;
}

void Config::SetConfigName(std::string name)
{
	configName = name;
}

vector<pair<string, string>> Config::ReadMapList(std::string key, vector<pair<string, string>>& values)
{

	for (vector<pair<string, string>>::iterator it = orderedKeyVals.begin(); it != orderedKeyVals.end(); it++)
	{
		if (!(*it).first.find(key + "["))
		{
			pair<string, string> assoc;
			//Pull the value from between the []'s
			assoc.first = (*it).first.substr((*it).first.find("[") + 1, (*it).first.length() - (*it).first.find("[") - 2);
			//Also store the value
			assoc.second = (*it).second;
			values.push_back(assoc);
		}
	}

	return values;
}
