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
		if (App.jsonConfig[sectionKey][key].contains("enabled"))
		{
			ret.isEnabled = App.jsonConfig[sectionKey][key]["enabled"].template get<bool>();
		}

		if (App.jsonConfig[sectionKey][key].contains("hotkey"))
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
		val = GetKeyCode(App.jsonConfig[sectionKey][key].template get<std::string>().c_str()).value;
	}

	return val;
}

std::vector<std::string> Config::GetArray(json::json_pointer sectionKey, std::string key, SettingsArray def)
{
	std::vector<std::string> val = def.defValues;
	if (App.jsonConfig.contains(sectionKey) && App.jsonConfig[sectionKey].contains(key))
	{
		val = App.jsonConfig[sectionKey][key].template get<std::vector<std::string>>();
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
				if (value.is_string() && id.size() <= 5 && id.find_first_not_of("0123456789") == string::npos && !id.empty())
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
	App.lootfilter.enableFilter.value = GetBool("/lootfilter"_json_pointer, "advanced_item_display", App.lootfilter.enableFilter);
	App.lootfilter.showIlvl.value = GetBool("/lootfilter"_json_pointer, "show_iLvl", App.lootfilter.showIlvl);
	App.lootfilter.detailedNotifications.value = GetInt("/lootfilter"_json_pointer, "detailed_notifications", App.lootfilter.detailedNotifications);

	App.lootfilter.alwaysShowStatRanges.value = GetBool("/lootfilter"_json_pointer, "always_show_stat_ranges", App.lootfilter.alwaysShowStatRanges);
	App.lootfilter.dropSounds.value = GetBool("/lootfilter"_json_pointer, "drop_sounds", App.lootfilter.dropSounds);
	App.lootfilter.classSkillsList.values = GetAssoc("/lootfilter"_json_pointer, "class_skills_list", App.lootfilter.classSkillsList);
	App.lootfilter.tabSkillsList.values = GetAssoc("/lootfilter"_json_pointer, "tab_skills_list", App.lootfilter.tabSkillsList);

	// Game settings
	App.game.experienceMeter.value = GetBool("/game"_json_pointer, "experience_meter", App.game.experienceMeter);
	App.game.alwaysShowItems.value = GetBool("/game"_json_pointer, "always_show_items", App.game.alwaysShowItems);

	App.screen.hideGamePassword.value = GetBool("/screen_info"_json_pointer, "hide_game_password", App.screen.hideGamePassword);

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
