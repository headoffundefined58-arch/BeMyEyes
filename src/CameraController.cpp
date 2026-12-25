#include "CameraController.h"

#include "REL/Relocation.h"
#include "SKSE/SKSE.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <iterator>
#include <string_view>

namespace BME
{
	namespace
	{
		// PlayerCamera::Update's call to TESCamera::Update, +0x1A6 into the function.
		// IDs: 49852 (SE) / 50784 (AE). Same call-site offset on both runtimes.
		constexpr std::uint64_t kPlayerCameraUpdateSE = 49852;
		constexpr std::uint64_t kPlayerCameraUpdateAE = 50784;
		constexpr std::ptrdiff_t kUpdateCallOffset = 0x1A6;

		using CameraUpdateFn = void (*)(RE::TESCamera*);
		CameraUpdateFn g_originalCameraUpdate = nullptr;

		void CameraUpdateThunk(RE::TESCamera* a_camera)
		{
			if (g_originalCameraUpdate) {
				g_originalCameraUpdate(a_camera);
			}
			try {
				CameraController::Get().PostCameraUpdate(a_camera);
			} catch (...) {
				// Never let an exception escape into the engine.
			}
		}

		RE::NiMatrix3 QuatToMatrix(const RE::NiQuaternion& a_q)
		{
			float w = a_q.w;
			float x = a_q.x;
			float y = a_q.y;
			float z = a_q.z;

			const float len = std::sqrt(w * w + x * x + y * y + z * z);
			if (len > 1e-6f && std::isfinite(len)) {
				w /= len;
				x /= len;
				y /= len;
				z /= len;
			} else {
				w = 1.0f;
				x = y = z = 0.0f;
			}

		// Skyrim stores NiMatrix3 in row-vector (transpose) convention.
		// FirstPersonState::Update writes this exact matrix into cameraRoot->local.rotate.
		// The standard right-handed formula is the transpose and inverts both yaw and pitch.
		RE::NiMatrix3 m;
		m.entry[0][0] = 1.0f - 2.0f * (y * y + z * z);
		m.entry[0][1] = 2.0f * (x * y - w * z);
		m.entry[0][2] = 2.0f * (x * z + w * y);
		m.entry[1][0] = 2.0f * (x * y + w * z);
		m.entry[1][1] = 1.0f - 2.0f * (x * x + z * z);
		m.entry[1][2] = 2.0f * (y * z - w * x);
		m.entry[2][0] = 2.0f * (x * z - w * y);
		m.entry[2][1] = 2.0f * (y * z + w * x);
		m.entry[2][2] = 1.0f - 2.0f * (x * x + y * y);
		return m;
		}

		// Depth-limited recursive search so a malformed graph can never recurse forever.
		RE::NiNode* FindNodeRecursive(RE::NiNode* a_node, const char* a_name, int a_depth)
		{
			if (!a_node || a_depth > 64 || !a_name) {
				return nullptr;
			}
			const char* nodeName = a_node->name.c_str();
			if (nodeName && std::strcmp(nodeName, a_name) == 0) {
				return a_node;
			}
			for (std::uint32_t i = 0; i < a_node->children.size(); ++i) {
				auto* child = a_node->children[i].get();
				if (!child) {
					continue;
				}
				if (auto* found = FindNodeRecursive(child->AsNode(), a_name, a_depth + 1)) {
					return found;
				}
			}
			return nullptr;
		}

		template <typename T, std::size_t N>
		constexpr std::size_t ArrayCount(const T (&)[N]) noexcept
		{
			return N;
		}

		const char* const kHeadNames[] = {
			"NPC Head [Head]",
			"NPC Head",
			"Head [Head]",
			"Bip01 Head",
			"HEAD",
			"NPCHead",
			"Head",
			"NPC Neck [Neck]",
			"Hair [Hair]",
			"Hair"
		};
		const char* const kEyeNames[] = {
			"NPCEyeBone",
			"NPC EyeBrow"
		};
		const char* const kLeftArmNames[] = {
			"NPC L UpperArm [LUar]",
			"NPC L UpperArm"
		};
		const char* const kRightArmNames[] = {
			"NPC R UpperArm [RUar]",
			"NPC R UpperArm"
		};
	}

	CameraController& CameraController::Get()
	{
		static CameraController instance;
		return instance;
	}

	bool CameraController::Install()
	{
		if (installed_) {
			return true;
		}
		try {
			const auto callSite = REL::RelocationID(kPlayerCameraUpdateSE, kPlayerCameraUpdateAE).address() + kUpdateCallOffset;
			const auto trampoline = SKSE::GetTrampoline().write_call<5>(callSite, reinterpret_cast<std::uintptr_t>(&CameraUpdateThunk));
			g_originalCameraUpdate = reinterpret_cast<CameraUpdateFn>(trampoline);
			installed_ = g_originalCameraUpdate != nullptr;
			SKSE::log::info("[BeMyEyes] camera hook installed at callSite=0x{:X} trampoline=0x{:X}", callSite, trampoline);
		} catch (const std::exception& e) {
			SKSE::log::error("[BeMyEyes] camera hook installation failed: {}", e.what());
			installed_ = false;
		} catch (...) {
			SKSE::log::error("[BeMyEyes] camera hook installation failed (unknown exception)");
			installed_ = false;
		}
		return installed_;
	}

	void CameraController::SetSmoothCamInterface(void* a_interface, SmoothCamAPI::InterfaceVersion a_version)
	{
		ReleaseSmoothCamControl();
		smoothCam_ = static_cast<SmoothCamAPI::IVSmoothCam1*>(a_interface);
		smoothCamVersion_ = a_version;
		if (smoothCam_) {
			SKSE::log::info("[BeMyEyes] SmoothCam API acquired (version={}, thread={})",
				static_cast<int>(a_version), smoothCam_->GetSmoothCamThreadId());
		}
	}

	void CameraController::ReleaseSmoothCamControl()
	{
		if (smoothCam_ && smoothCamControl_) {
			smoothCam_->ReleaseCameraControl(SKSE::GetPluginHandle());
			smoothCamControl_ = false;
		}
	}

	void CameraController::SyncSmoothCamControl(bool a_firstPerson)
	{
		if (!smoothCam_ || disabledByConflict_ || !settings_.enabled) {
			ReleaseSmoothCamControl();
			return;
		}
		const auto handle = SKSE::GetPluginHandle();
		if (!a_firstPerson) {
			if (smoothCamControl_) {
				smoothCam_->ReleaseCameraControl(handle);
				smoothCamControl_ = false;
			}
			return;
		}
		if (smoothCamControl_) {
			return;
		}
		const auto result = smoothCam_->RequestCameraControl(handle);
		if (result == SmoothCamAPI::APIResult::OK || result == SmoothCamAPI::APIResult::AlreadyGiven) {
			smoothCamControl_ = true;
			// Keep SmoothCam's third-person interpolators warm so handing back is seamless.
			if (smoothCamVersion_ >= SmoothCamAPI::InterfaceVersion::V2) {
				static_cast<SmoothCamAPI::IVSmoothCam2*>(smoothCam_)->RequestInterpolatorUpdates(handle, true);
			}
			SKSE::log::info("[BeMyEyes] SmoothCam camera control acquired");
		}
	}

	void CameraController::ResetRuntimeState()
	{
		ReleaseSmoothCamControl();
		hasPos_ = false;
		hasFov_ = false;
		hasTime_ = false;
		smoothZ_ = 0.0f;
		fovCurrent_ = settings_.baseFOV;
		ResetBodyCache();
		frameCount_ = 0;
	}

	void CameraController::PostCameraUpdate(RE::TESCamera* a_camera)
	{
		if (!a_camera || !installed_ || disabledByConflict_ || !settings_.enabled) {
			ReleaseSmoothCamControl();
			return;
		}

		auto* playerCamera = static_cast<RE::PlayerCamera*>(a_camera);
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}

		auto* currentState = playerCamera->currentState.get();

		// ---- POV switch anti-clipping: skip the 3rd -> 1st camera tween ----
		// Vanilla's tween linearly flies the camera from behind the character to the
		// eye position, sweeping straight through the torso/head. Snap directly to
		// FirstPersonState instead so the camera never passes inside the body.
		if (currentState && (currentState->id == RE::CameraStates::kTween ||
		                     currentState->id == RE::CameraStates::kPCTransition) &&
		    lastStableState_ == RE::CameraStates::kThirdPerson) {
			auto* fpStateObj = playerCamera->cameraStates[RE::CameraStates::kFirstPerson].get();
			if (fpStateObj) {
				playerCamera->SetState(fpStateObj);
				RE::BSTSmartPointer<RE::TESCameraState> nextState;
				fpStateObj->Update(nextState);
				currentState = playerCamera->currentState.get();
				SKSE::log::info("[BeMyEyes] skipped 3rd->1st tween (no body clip)");
			}
		}
		if (currentState && currentState->id != RE::CameraStates::kTween &&
		    currentState->id != RE::CameraStates::kPCTransition) {
			lastStableState_ = currentState->id;
		}

		const bool inFirstPerson = currentState && currentState->id == RE::CameraStates::kFirstPerson;
		SyncSmoothCamControl(inFirstPerson);
		if (!inFirstPerson) {
			RestoreBody(player);
			hasPos_ = false;
			return;
		}

		if (player->IsDead()) {
			RestoreBody(player);
			return;
		}

		if (auto* ui = RE::UI::GetSingleton(); ui && ui->IsMenuOpen("MapMenu")) {
			return;
		}

		auto* body3D = player->Get3D(false);
		auto* bodyNode = body3D ? body3D->AsNode() : nullptr;
		auto* cameraRoot = playerCamera->cameraRoot.get();
		if (!bodyNode || !cameraRoot) {
			return;
		}

		// ---- time step ----
		const auto now = std::chrono::steady_clock::now();
		float dt = 1.0f / 60.0f;
		if (hasTime_) {
			dt = std::chrono::duration<float>(now - lastTime_).count();
		}
		hasTime_ = true;
		lastTime_ = now;
		dt = std::clamp(dt, 0.001f, 0.1f);

		++frameCount_;

		// ---- vanilla first person leftovers that must not influence our camera ----
		auto* fpState = static_cast<RE::FirstPersonState*>(currentState);
		fpState->sittingRotation = 0.0f;
		fpState->currentPitchOffset = 0.0f;
		fpState->targetPitchOffset = 0.0f;
		fpState->dampeningOffset.x = 0.0f;
		fpState->dampeningOffset.y = 0.0f;
		fpState->dampeningOffset.z = 0.0f;
		fpState->lastFrameSpringVelocity.x = 0.0f;
		fpState->lastFrameSpringVelocity.y = 0.0f;
		fpState->lastFrameSpringVelocity.z = 0.0f;
		if (settings_.disableAutoVanity) {
			playerCamera->allowAutoVanityMode = false;
		}

		// ---- body visibility (see your own body in first person) ----
		ApplyBodyVisibility(player, bodyNode);

		// ---- rotation: engine base view quaternion, without spring / sway ----
		RE::NiMatrix3 rotation;
		if (!ComputeRotation(fpState, player, rotation)) {
			return;
		}

		// ---- position: keep the engine's character-driven first-person camera ----
		// FirstPersonState::Update already computes the eye position from the actor's
		// animated skeleton (height, crouch, sit, swim, jump, high heels, head bob).
		// We do NOT invent a separate eye height or jam the camera into the eye bone;
		// instead the body model is aligned to the camera below (community approach).
		const auto position = player->GetPosition();
		RE::NiPoint3 cameraPosition = cameraRoot->local.translate;
		if (!std::isfinite(cameraPosition.x) || !std::isfinite(cameraPosition.y) || !std::isfinite(cameraPosition.z)) {
			cameraPosition = position;
		}

		bool jumping = false;
		if (auto* controller = player->GetCharController()) {
			jumping = controller->flags.all(RE::CHARACTER_FLAGS::kJumping);
		}

		if (jumping) {
			cameraPosition.z += settings_.jumpEyeOffset;
		}

		// Align the visible third-person body so its eyes sit at the camera position.
		AlignBodyToCamera(player, bodyNode, cameraPosition);

		// ---- FOV: fixed 115 base sector, per-race, light/eye adaptation ----
		const float darkness = ComputeDarkness(player);
		const float targetFov = std::clamp(
			[&]() {
				float raceFov = settings_.baseFOV;
				if (auto* race = player->GetRace()) {
					if (const char* id = race->GetFormEditorID(); id && *id) {
						raceFov = settings_.GetRaceFOV(id);
					}
				}
				return raceFov + settings_.lightFOVRange * (darkness * 2.0f - 1.0f);
			}(),
			settings_.minFOV,
			settings_.maxFOV);

		if (!hasFov_) {
			fovCurrent_ = targetFov;
			hasFov_ = true;
		} else {
			const float alpha = 1.0f - std::exp(-settings_.adaptSpeed * dt);
			fovCurrent_ += (targetFov - fovCurrent_) * alpha;
		}
		playerCamera->worldFOV = fovCurrent_;
		playerCamera->firstPersonFOV = fovCurrent_;

		// ---- near plane: pull closer when looking down to avoid body/near clipping ----
		if (settings_.adjustNearPlane && cameraRoot->children.size() > 0) {
			if (auto* niCamera = reinterpret_cast<RE::NiCamera*>(cameraRoot->children[0].get())) {
				const float forwardZ = rotation.entry[1][2];  // row-vector: camera local +Y maps to row 1
				const float lookingDown = std::clamp(-forwardZ, 0.0f, 1.0f);
				const float nearDist = settings_.nearDefault + (settings_.nearLookingDown - settings_.nearDefault) * (lookingDown * lookingDown);
				niCamera->GetRuntimeData2().viewFrustum.fNear = nearDist;
			}
		}

		// ---- commit camera transform ----
		cameraRoot->local.rotate = rotation;
		cameraRoot->local.translate = cameraPosition;
		RE::NiUpdateData updateData{};
		updateData.time = 0.0f;
		updateData.flags = RE::NiUpdateData::Flag::kDirty;
		cameraRoot->Update(updateData);

		if (settings_.debugLog && (frameCount_ % 120) == 0) {
			SKSE::log::info("[BeMyEyes] fp pos=({:.1f},{:.1f},{:.1f}) actorZ={:.2f} vanilla=({:.1f},{:.1f},{:.1f}) eyeBone={} fpEye={} jump={} fov={:.2f} target={:.2f} dark={:.2f}",
				cameraPosition.x, cameraPosition.y, cameraPosition.z, position.z,
				cameraRoot->local.translate.x, cameraRoot->local.translate.y, cameraRoot->local.translate.z,
				eye_ ? 1 : 0, fpEye_ ? 1 : 0, jumping, fovCurrent_, targetFov, darkness);
		}
	}

	RE::NiAVObject* CameraController::FindInBody(RE::NiNode* a_body, const char* const* a_candidates, std::size_t a_count) const
	{
		for (std::size_t i = 0; i < a_count; ++i) {
			if (auto* node = FindNodeRecursive(a_body, a_candidates[i], 0)) {
				return node;
			}
		}
		return nullptr;
	}

	void CameraController::ResetBodyCache()
	{
		body3D_ = nullptr;
		bodyNode_ = nullptr;
		bodyTranslated_ = false;
		head_ = {};
		leftArm_ = {};
		rightArm_ = {};
		eye_ = nullptr;
		eyeSearched_ = false;
		fpEye_ = nullptr;
		fpEyeSearched_ = false;
		headAttachments_.clear();
	}

	void CameraController::RestoreBody(RE::PlayerCharacter* a_player)
	{
		if (!body3D_) {
			return;
		}
		const auto* current3D = a_player ? a_player->Get3D(false) : nullptr;
		if (current3D == body3D_) {
			auto restoreNode = [](SavedNode& a_saved) {
				if (!a_saved.node) {
					return;
				}
				a_saved.node->local.scale = a_saved.originalScale;
				a_saved.node->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
			};
			restoreNode(head_);
			restoreNode(leftArm_);
			restoreNode(rightArm_);
			for (auto& attachment : headAttachments_) {
				restoreNode(attachment);
			}
			if (bodyTranslated_ && bodyNode_ && bodyNode_ == body3D_) {
				bodyNode_->local.translate = bodyOriginalTranslate_;
				RE::NiUpdateData updateData{};
				updateData.flags = RE::NiUpdateData::Flag::kDirty;
				bodyNode_->Update(updateData);
			}
		}
		ResetBodyCache();
	}

	void CameraController::ApplyBodyVisibility(RE::PlayerCharacter* a_player, RE::NiNode* a_body)
	{
		if (body3D_ != a_body) {
			// A new 3D model: drop cached pointers without touching the old (possibly freed) nodes.
			ResetBodyCache();
			body3D_ = a_body;
		}

		if (settings_.showBody) {
			a_body->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
		}

		auto hideNode = [](RE::NiAVObject* a_node, bool a_hide, float a_originalScale) {
			if (!a_node) {
				return;
			}
			if (a_hide) {
				a_node->GetFlags().set(RE::NiAVObject::Flag::kHidden);
				if (a_node->local.scale > 0.0015f) {
					a_node->local.scale = 0.001f;
				}
			} else {
				a_node->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
				if (a_node->local.scale < 0.0015f) {
					a_node->local.scale = a_originalScale;
				}
			}
		};

		auto applyHide = [&](SavedNode& a_saved, const char* const* a_names, std::size_t a_count, bool a_hide) {
			if (!a_saved.searched) {
				a_saved.searched = true;
				a_saved.node = FindInBody(a_body, a_names, a_count);
				if (a_saved.node) {
					a_saved.originalScale = a_saved.node->local.scale;
				}
			}
			hideNode(a_saved.node, a_hide, a_saved.originalScale);
		};

		if (settings_.showBody) {
			applyHide(head_, kHeadNames, ArrayCount(kHeadNames), settings_.hideHead);
			applyHide(leftArm_, kLeftArmNames, ArrayCount(kLeftArmNames), settings_.hideThirdPersonArms);
			applyHide(rightArm_, kRightArmNames, ArrayCount(kRightArmNames), settings_.hideThirdPersonArms);

			// Hair/helmets/ears are separate biped part clones and may not be children
			// of the skeleton head node. Hide all head-worn attachments too so the
			// camera never looks at the inside or top of a helmet/hair mesh.
			if (settings_.hideHead) {
				static constexpr RE::BIPED_OBJECT kHeadSlots[] = {
					RE::BIPED_OBJECTS::kHead,
					RE::BIPED_OBJECTS::kHair,
					RE::BIPED_OBJECTS::kLongHair,
					RE::BIPED_OBJECTS::kCirclet,
					RE::BIPED_OBJECTS::kEars,
					RE::BIPED_OBJECTS::kModFaceJewelry,
					RE::BIPED_OBJECTS::kModMouth,
					RE::BIPED_OBJECTS::kDecapitateHead
				};
				const auto& biped = a_player->GetBiped(false);
				if (biped) {
					for (auto slot : kHeadSlots) {
						auto* part = biped->objects[slot].partClone.get();
						if (!part) {
							continue;
						}
						bool found = false;
						for (const auto& existing : headAttachments_) {
							if (existing.node == part) {
								found = true;
								break;
							}
						}
						if (found) {
							continue;
						}
						SavedNode saved{};
						saved.searched = true;
						saved.node = part;
						saved.originalScale = part->local.scale;
						hideNode(part, true, saved.originalScale);
						headAttachments_.push_back(saved);
					}
				}
			}
		}

		if (!eyeSearched_) {
			eyeSearched_ = true;
			eye_ = FindInBody(a_body, kEyeNames, ArrayCount(kEyeNames));
		}
		if (!fpEyeSearched_) {
			fpEyeSearched_ = true;
			if (auto* fp3D = a_player->Get3D(true)) {
				if (auto* fpNode = fp3D->AsNode()) {
					fpEye_ = FindInBody(fpNode, kEyeNames, ArrayCount(kEyeNames));
				}
			}
		}
	}

	void CameraController::AlignBodyToCamera(RE::PlayerCharacter* a_player, RE::NiNode* a_body, const RE::NiPoint3& a_cameraPos)
	{
		if (!settings_.showBody || !head_.node) {
			return;
		}

		// Community approach (ImprovedCameraSE): instead of jamming the camera into
		// the eye bone, move the visible body so its eye position coincides with the
		// engine's character-driven camera. The camera itself keeps following the actor.
		if (!bodyTranslated_) {
			bodyNode_ = a_body;
			bodyOriginalTranslate_ = a_body->local.translate;
			bodyTranslated_ = true;
		}

		const float scale = std::clamp(a_body->world.scale, 0.1f, 10.0f);
		RE::NiPoint3 eyeLocal{ 0.0f, 6.0f, 10.0f };  // fallback: head pivot to eye
		if (eye_) {
			eyeLocal = eye_->local.translate;
		}
		eyeLocal.x *= head_.originalScale * scale;
		eyeLocal.y *= head_.originalScale * scale;
		eyeLocal.z *= head_.originalScale * scale;

		const auto& m = head_.node->world.rotate;
		const RE::NiPoint3 eyeOffset{
			eyeLocal.x * m.entry[0][0] + eyeLocal.y * m.entry[1][0] + eyeLocal.z * m.entry[2][0],
			eyeLocal.x * m.entry[0][1] + eyeLocal.y * m.entry[1][1] + eyeLocal.z * m.entry[2][1],
			eyeLocal.x * m.entry[0][2] + eyeLocal.y * m.entry[1][2] + eyeLocal.z * m.entry[2][2]
		};
		const RE::NiPoint3 eyeWorld = head_.node->world.translate + eyeOffset;
		RE::NiPoint3 delta{ a_cameraPos.x - eyeWorld.x, a_cameraPos.y - eyeWorld.y, a_cameraPos.z - eyeWorld.z };
		const float dist = delta.Length();
		if (!std::isfinite(dist) || dist < 0.01f || dist > 80.0f) {
			return;
		}
		a_body->local.translate += delta;
		RE::NiUpdateData updateData{};
		updateData.flags = RE::NiUpdateData::Flag::kDirty;
		a_body->Update(updateData);
	}

	float CameraController::ComputeDarkness(RE::PlayerCharacter* a_player) const
	{
		auto* cell = a_player->GetParentCell();
		if (cell && cell->IsInteriorCell()) {
			float luminance = settings_.interiorBrightRef * 0.5f;
			if (auto* lighting = cell->GetLighting()) {
				luminance = (static_cast<float>(lighting->ambient.red) + static_cast<float>(lighting->ambient.green) + static_cast<float>(lighting->ambient.blue)) / 3.0f;
			}
			return std::clamp(1.0f - luminance / settings_.interiorBrightRef, 0.0f, 1.0f);
		}

		float daylight = 0.0f;
		if (auto* sky = RE::Sky::GetSingleton()) {
			const float hour = sky->currentGameHour;
			if (hour >= 7.0f && hour <= 18.0f) {
				daylight = 1.0f;
			} else if (hour > 5.0f && hour < 7.0f) {
				daylight = (hour - 5.0f) * 0.5f;
			} else if (hour > 18.0f && hour < 20.0f) {
				daylight = (20.0f - hour) * 0.5f;
			}
			if (sky->IsRaining() || sky->IsSnowing()) {
				daylight *= 0.65f;
			}
		} else {
			daylight = 1.0f;
		}
		return std::clamp(1.0f - daylight, 0.0f, 1.0f);
	}

	bool CameraController::ComputeRotation(RE::FirstPersonState* a_state, RE::PlayerCharacter* a_player, RE::NiMatrix3& a_out) const
	{
		if (!a_state) {
			return false;
		}
		void** vtable = *reinterpret_cast<void***>(a_state);
		if (!vtable) {
			return false;
		}

		// TESCameraState: [0] dtor, [1] Begin, [2] End, [3] Update, [4] GetRotation.
		using GetRotationFn = void (*)(RE::FirstPersonState*, RE::NiQuaternion*);
		const auto getRotation = reinterpret_cast<GetRotationFn>(vtable[4]);
		if (!getRotation) {
			return false;
		}

		RE::NiQuaternion q{};
		if (settings_.zeroAnimationSway && a_state->firstPersonCameraObj) {
			// Feed GetRotation a yaw-only camera object: the engine then returns
			// the pure look direction with no animation-driven head sway.
			auto* camObj = a_state->firstPersonCameraObj;
			const RE::NiMatrix3 saved = camObj->world.rotate;
			camObj->world.rotate.SetEulerAnglesXYZ(0.0f, 0.0f, a_player->GetAngleZ());
			getRotation(a_state, &q);
			camObj->world.rotate = saved;
		} else {
			getRotation(a_state, &q);
		}

		a_out = QuatToMatrix(q);
		return true;
	}
}
