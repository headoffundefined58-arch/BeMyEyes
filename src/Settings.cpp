#include "Settings.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cwctype>
#include <fstream>

namespace BME
{
	namespace
	{
		std::string Trim(std::string s)
		{
			auto notSpace = [](unsigned char c) { return !std::isspace(c); };
			s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
			s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
			return s;
		}

		std::string Lower(std::string s)
		{
			for (auto& c : s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return s;
		}

		bool ToBool(const std::string& a_value, bool a_default)
		{
			const auto v = Lower(Trim(a_value));
			if (v == "1" || v == "true" || v == "yes" || v == "on") {
				return true;
			}
			if (v == "0" || v == "false" || v == "no" || v == "off") {
				return false;
			}
			return a_default;
		}

		float ToFloat(const std::string& a_value, float a_default, float a_min, float a_max)
		{
			try {
				const float v = std::stof(Trim(a_value));
				if (!std::isfinite(v)) {
					return a_default;
				}
				return std::clamp(v, a_min, a_max);
			} catch (...) {
				return a_default;
			}
		}

		std::vector<std::wstring> SplitDLLs(const std::string& a_value)
		{
			std::vector<std::wstring> out;
			std::string cur;
			auto flush = [&]() {
				cur = Trim(cur);
				if (cur.empty()) {
					return;
				}
				std::wstring w(cur.begin(), cur.end());
				std::transform(w.begin(), w.end(), w.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
				if (w.find(L".dll") == std::wstring::npos) {
					w += L".dll";
				}
				out.push_back(std::move(w));
				cur.clear();
			};
			for (const char c : a_value) {
				if (c == '|' || c == ';' || c == ',') {
					flush();
				} else if (c != '"') {
					cur.push_back(c);
				}
			}
			flush();
			return out;
		}

		void ApplyKey(Settings& s, const std::string& a_section, const std::string& a_key, const std::string& a_val)
		{
			if (a_section == "general") {
				if (a_key == "benabled") { s.enabled = ToBool(a_val, s.enabled); }
				else if (a_key == "bshowbody") { s.showBody = ToBool(a_val, s.showBody); }
				else if (a_key == "bhidehead") { s.hideHead = ToBool(a_val, s.hideHead); }
				else if (a_key == "bhide3rdpersonarms") { s.hideThirdPersonArms = ToBool(a_val, s.hideThirdPersonArms); }
				else if (a_key == "bzeroanimationsway") { s.zeroAnimationSway = ToBool(a_val, s.zeroAnimationSway); }
				else if (a_key == "badjustnearplane") { s.adjustNearPlane = ToBool(a_val, s.adjustNearPlane); }
				else if (a_key == "bdisableautovanity") { s.disableAutoVanity = ToBool(a_val, s.disableAutoVanity); }
				else if (a_key == "bdebuglog") { s.debugLog = ToBool(a_val, s.debugLog); }
			} else if (a_section == "camera") {
				if (a_key == "fbasefov") { s.baseFOV = ToFloat(a_val, s.baseFOV, 40.0f, 150.0f); }
				else if (a_key == "fminfov") { s.minFOV = ToFloat(a_val, s.minFOV, 40.0f, 150.0f); }
				else if (a_key == "fmaxfov") { s.maxFOV = ToFloat(a_val, s.maxFOV, 40.0f, 150.0f); }
				else if (a_key == "flightfovrange") { s.lightFOVRange = ToFloat(a_val, s.lightFOVRange, 0.0f, 20.0f); }
				else if (a_key == "fadaptspeed") { s.adaptSpeed = ToFloat(a_val, s.adaptSpeed, 0.01f, 20.0f); }
				else if (a_key == "feyeheightratio") { s.eyeHeightRatio = ToFloat(a_val, s.eyeHeightRatio, 0.3f, 1.2f); }
				else if (a_key == "fsneakeyeratio") { s.sneakEyeRatio = ToFloat(a_val, s.sneakEyeRatio, 0.2f, 1.2f); }
				else if (a_key == "fswimeyeratio") { s.swimEyeRatio = ToFloat(a_val, s.swimEyeRatio, 0.2f, 1.2f); }
				else if (a_key == "fsiteyeratio") { s.sitEyeRatio = ToFloat(a_val, s.sitEyeRatio, 0.2f, 1.2f); }
				else if (a_key == "fjumpeyeoffset") { s.jumpEyeOffset = ToFloat(a_val, s.jumpEyeOffset, -64.0f, 128.0f); }
				else if (a_key == "fpositionsmooth") { s.positionSmooth = ToFloat(a_val, s.positionSmooth, 0.1f, 120.0f); }
				else if (a_key == "fjumpsmooth") { s.jumpSmooth = ToFloat(a_val, s.jumpSmooth, 0.1f, 120.0f); }
				else if (a_key == "frotsmooth") { s.rotSmooth = ToFloat(a_val, s.rotSmooth, 0.1f, 120.0f); }
				else if (a_key == "feyeheightmin") { s.eyeHeightMin = ToFloat(a_val, s.eyeHeightMin, 1.0f, 500.0f); }
				else if (a_key == "feyeheightmax") { s.eyeHeightMax = ToFloat(a_val, s.eyeHeightMax, 1.0f, 1000.0f); }
				else if (a_key == "busearacefov") { s.useRaceFOV = ToBool(a_val, s.useRaceFOV); }
			} else if (a_section == "bodycollision") {
				if (a_key == "benablebodycollision") { s.bodyCollision = ToBool(a_val, s.bodyCollision); }
				else if (a_key == "fbodycollisionmargin") { s.bodyCollisionMargin = ToFloat(a_val, s.bodyCollisionMargin, 0.0f, 16.0f); }
				else if (a_key == "fheadradiusside") { s.headRadiusSide = ToFloat(a_val, s.headRadiusSide, 4.0f, 32.0f); }
				else if (a_key == "fheadradiusforward") { s.headRadiusForward = ToFloat(a_val, s.headRadiusForward, 4.0f, 32.0f); }
				else if (a_key == "fheadradiusup") { s.headRadiusUp = ToFloat(a_val, s.headRadiusUp, 4.0f, 32.0f); }
				else if (a_key == "ftorusradius") { s.torsoRadius = ToFloat(a_val, s.torsoRadius, 4.0f, 32.0f); }
				else if (a_key == "fmaxcollisionpush") { s.maxCollisionPush = ToFloat(a_val, s.maxCollisionPush, 1.0f, 64.0f); }
			} else if (a_section == "light") {
				if (a_key == "finteriorbrightref") { s.interiorBrightRef = ToFloat(a_val, s.interiorBrightRef, 1.0f, 255.0f); }
			} else if (a_section == "nearplane") {
				if (a_key == "fneardefault") { s.nearDefault = ToFloat(a_val, s.nearDefault, 0.5f, 60.0f); }
				else if (a_key == "fnearlookingdown") { s.nearLookingDown = ToFloat(a_val, s.nearLookingDown, 0.5f, 60.0f); }
			} else if (a_section == "compatibility") {
				if (a_key == "bautodisableonconflict") { s.autoDisableOnConflict = ToBool(a_val, s.autoDisableOnConflict); }
				else if (a_key == "sconflictdlls") { s.conflictDLLs = SplitDLLs(a_val); }
			}
		}
	}

	float Settings::GetRaceFOV(const std::string& a_editorID) const
	{
		if (!useRaceFOV || a_editorID.empty()) {
			return baseFOV;
		}
		auto id = Lower(a_editorID);
		if (auto it = raceFOV.find(id); it != raceFOV.end()) {
			return it->second;
		}
		// Fallback: "NordRace" -> "nord"
		if (id.size() > 4 && id.compare(id.size() - 4, 4, "race") == 0) {
			id.erase(id.size() - 4);
			if (auto it = raceFOV.find(id); it != raceFOV.end()) {
				return it->second;
			}
		}
		return baseFOV;
	}

	bool LoadSettings(const std::string& a_iniPath, Settings& a_out)
	{
		// Default conflict list. Overridden by [Compatibility] sConflictDLLs.
		a_out.conflictDLLs = {
			L"improvedcamerase.dll",
			L"improvedcamera.dll",
			L"improvedcamerase-ng.dll",
			L"firstpersonplugin.dll",
			L"ifpv.dll",
			L"enhancedcamera.dll",
			L"enhancedcamerase.dll",
			L"firstpersoncamera.dll"
		};

		std::ifstream in(a_iniPath);
		if (!in.is_open()) {
			return false;
		}

		std::string section;
		std::string line;
		bool first = true;
		while (std::getline(in, line)) {
			if (first) {
				first = false;
				if (line.size() >= 3 &&
					static_cast<unsigned char>(line[0]) == 0xEF &&
					static_cast<unsigned char>(line[1]) == 0xBB &&
					static_cast<unsigned char>(line[2]) == 0xBF) {
					line.erase(0, 3);
				}
			}
			line = Trim(line);
			if (line.empty() || line[0] == ';' || line[0] == '#') {
				continue;
			}
			if (line.front() == '[' && line.back() == ']') {
				section = Lower(Trim(line.substr(1, line.size() - 2)));
				continue;
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			const auto key = Lower(Trim(line.substr(0, eq)));
			const auto val = Trim(line.substr(eq + 1));
			if (key.empty()) {
				continue;
			}

			try {
				if (section == "racefov") {
					// Keys: vanilla EditorIDs such as NordRace / KhajiitRace, or bare Nord / Khajiit.
					a_out.raceFOV[key] = ToFloat(val, a_out.baseFOV, 40.0f, 150.0f);
				} else {
					ApplyKey(a_out, section, key, val);
				}
			} catch (...) {
				// Keep going: one bad line must not abort config loading.
			}
		}

		// Normalise ranges.
		if (a_out.minFOV > a_out.maxFOV) {
			std::swap(a_out.minFOV, a_out.maxFOV);
		}
		a_out.baseFOV = std::clamp(a_out.baseFOV, a_out.minFOV, a_out.maxFOV);
		if (a_out.eyeHeightMin > a_out.eyeHeightMax) {
			std::swap(a_out.eyeHeightMin, a_out.eyeHeightMax);
		}
		// Race values are clamped into the global eye/human range.
		for (auto& [id, fov] : a_out.raceFOV) {
			fov = std::clamp(fov, a_out.minFOV, a_out.maxFOV);
		}
		return true;
	}
}
