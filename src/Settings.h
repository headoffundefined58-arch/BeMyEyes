#pragma once

#include <string>
#include <unordered_map>
#include <vector>

namespace BME
{
	struct Settings
	{
		// ---- General ----
		bool  enabled               = true;
		bool  showBody              = true;
		bool  hideHead              = true;
		bool  hideThirdPersonArms   = true;
		bool  zeroAnimationSway     = false;
		bool  adjustNearPlane       = true;
		bool  disableAutoVanity     = true;
		bool  debugLog              = false;

		// ---- Camera (native eye position / rotation: zero input latency) ----
		float baseFOV          = 115.0f;
		float minFOV           = 95.0f;
		float maxFOV           = 130.0f;
		float lightFOVRange    = 4.0f;   // dark -> +range, bright -> -range
		float adaptSpeed       = 1.2f;   // eye adaptation, 1/s (FOV only)
		float eyeHeightRatio   = 0.925f;
		float sneakEyeRatio    = 0.62f;
		float swimEyeRatio     = 0.80f;
		float sitEyeRatio      = 0.55f;
		float jumpEyeOffset    = 0.0f;
		float eyeHeightMin     = 20.0f;
		float eyeHeightMax     = 400.0f;

		// ---- Body collision shell ----
		bool  bodyCollision        = true;
		float bodyCollisionMargin  = 2.0f;
		float headRadiusSide       = 11.0f;
		float headRadiusForward    = 9.5f;
		float headRadiusUp         = 12.5f;
		float torsoRadius          = 13.0f;
		float maxCollisionPush     = 8.0f;

		// ---- Environment light ----
		float interiorBrightRef = 150.0f;

		// ---- Near plane anti-clipping ----
		float nearDefault     = 2.0f;
		float nearLookingDown = 1.0f;

		// ---- Race FOV (lower-case EditorID -> FOV) ----
		bool                                   useRaceFOV = true;
		std::unordered_map<std::string, float> raceFOV;

		// ---- Compatibility ----
		bool                     autoDisableOnConflict = true;
		std::vector<std::wstring> conflictDLLs;

		float GetRaceFOV(const std::string& a_editorID) const;
	};

	// Loads BeMyEyes.ini from a_iniPath. Never throws: bad values keep defaults.
	bool LoadSettings(const std::string& a_iniPath, Settings& a_out);
}
