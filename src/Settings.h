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
		bool  zeroAnimationSway     = true;
		bool  adjustNearPlane       = true;
		bool  disableAutoVanity     = true;
		bool  debugLog              = false;

		// ---- Camera / gimbal ----
		float baseFOV          = 115.0f;
		float minFOV           = 95.0f;
		float maxFOV           = 130.0f;
		float lightFOVRange    = 4.0f;   // dark -> +range, bright -> -range
		float adaptSpeed       = 1.2f;   // eye adaptation, 1/s
		float eyeHeightRatio   = 0.925f;
		float sneakEyeRatio    = 0.62f;
		float swimEyeRatio     = 0.80f;
		float sitEyeRatio      = 0.55f;
		float jumpEyeOffset    = 0.0f;
		float positionSmooth   = 18.0f;  // gimbal translation damping, 1/s
		float jumpSmooth       = 30.0f;  // airborne damping, 1/s
		float rotSmooth        = 28.0f;  // gimbal rotation damping, 1/s
		float eyeHeightMin     = 20.0f;
		float eyeHeightMax     = 400.0f;

		// ---- Body collision shell ----
		bool  bodyCollision        = true;
		float bodyCollisionMargin  = 3.0f;
		float headRadiusSide       = 11.0f;
		float headRadiusForward    = 11.5f;
		float headRadiusUp         = 12.5f;
		float torsoRadius          = 13.0f;
		float maxCollisionPush     = 20.0f;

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
