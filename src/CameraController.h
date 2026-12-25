#pragma once

#include "Settings.h"
#include "SmoothCamAPI.h"
#include "RE/Skyrim.h"

#include <chrono>
#include <vector>

namespace BME
{
	class CameraController
	{
	public:
		static CameraController& Get();

		// Installs the PlayerCamera::Update call-site hook. Returns false on failure.
		bool Install();

		void SetSettings(const Settings& a_settings) { settings_ = a_settings; }
		Settings&       GetSettings() { return settings_; }
		const Settings& GetSettings() const { return settings_; }

		void SetDisabledByConflict(bool a_disabled) { disabledByConflict_ = a_disabled; }
		bool IsDisabledByConflict() const { return disabledByConflict_; }
		bool IsInstalled() const { return installed_; }

		void SetSmoothCamInterface(void* a_interface, SmoothCamAPI::InterfaceVersion a_version);
		void ReleaseSmoothCamControl();

		void ResetRuntimeState();

		// Called right after PlayerCamera's internal TESCamera::Update() call.
		void PostCameraUpdate(RE::TESCamera* a_camera);

	private:
		CameraController() = default;

		void        ApplyBodyVisibility(RE::PlayerCharacter* a_player, RE::NiNode* a_body);
		void        AlignBodyToCamera(RE::PlayerCharacter* a_player, RE::NiNode* a_body, const RE::NiPoint3& a_cameraPos);
		void        RestoreBody(RE::PlayerCharacter* a_player);
		void        ResetBodyCache();
		RE::NiAVObject* FindInBody(RE::NiNode* a_body, const char* const* a_candidates, std::size_t a_count) const;
		float       ComputeDarkness(RE::PlayerCharacter* a_player) const;
		bool        ComputeRotation(RE::FirstPersonState* a_state, RE::PlayerCharacter* a_player, RE::NiMatrix3& a_out) const;
		void        SyncSmoothCamControl(bool a_firstPerson);

		struct SavedNode
		{
			RE::NiAVObject* node{ nullptr };
			float           originalScale{ 1.0f };
			bool            searched{ false };
		};

		Settings settings_{};
		bool     installed_{ false };
		bool     disabledByConflict_{ false };

		// Reused per-frame state (main thread only).
		bool                                  hasTime_{ false };
		std::chrono::steady_clock::time_point lastTime_{};
		bool                                  hasPos_{ false };
		float                                 smoothZ_{ 0.0f };
		bool                                  hasFov_{ false };
		float                                 fovCurrent_{ 115.0f };

		// First-person body cache.
		RE::NiAVObject* body3D_{ nullptr };
		SavedNode       head_{};
		SavedNode       leftArm_{};
		SavedNode       rightArm_{};
		RE::NiAVObject* eye_{ nullptr };
		bool            eyeSearched_{ false };
		bool            bodyTranslated_{ false };
		RE::NiAVObject* bodyNode_{ nullptr };
		RE::NiPoint3    bodyOriginalTranslate_{};
		RE::CameraState lastStableState_{ RE::CameraStates::kThirdPerson };
		RE::NiAVObject* fpEye_{ nullptr };
		bool            fpEyeSearched_{ false };
		std::vector<SavedNode> headAttachments_{};

		// SmoothCam mod API (camera control handoff while in first person).
		SmoothCamAPI::IVSmoothCam1*       smoothCam_{ nullptr };
		SmoothCamAPI::InterfaceVersion    smoothCamVersion_{ SmoothCamAPI::InterfaceVersion::V1 };
		bool                              smoothCamControl_{ false };

		// Debug counters.
		std::uint64_t frameCount_{ 0 };
	};
}
