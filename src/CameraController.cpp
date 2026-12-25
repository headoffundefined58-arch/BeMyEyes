#include "CameraController.h"

#include "REL/Relocation.h"
#include "SKSE/SKSE.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <exception>
#include <iterator>
#include <string>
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

		std::string LowerAscii(const char* a_str)
		{
			std::string out = a_str ? a_str : "";
			for (auto& c : out) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return out;
		}

		bool NameContains(RE::NiAVObject* a_node, const char* a_needle)
		{
			if (!a_node) {
				return false;
			}
			return LowerAscii(a_node->name.c_str()).find(a_needle) != std::string::npos;
		}

		RE::NiPoint3 PushOutOfEllipsoid(const RE::NiPoint3& a_point, const RE::NiPoint3& a_center,
		                                const RE::NiMatrix3& a_rot, const RE::NiPoint3& a_radii)
		{
			const RE::NiPoint3 local = a_rot.Transpose() * (a_point - a_center);
			const RE::NiPoint3 norm{ local.x / a_radii.x, local.y / a_radii.y, local.z / a_radii.z };
			const float len = norm.Length();
			if (len >= 1.0f) {
				return a_point;
			}
			RE::NiPoint3 exitLocal;
			if (len < 1e-4f) {
				exitLocal = { 0.0f, a_radii.y, 0.0f };  // degenerate case: exit through the face
			} else {
				exitLocal = { norm.x / len * a_radii.x, norm.y / len * a_radii.y, norm.z / len * a_radii.z };
			}
			return a_center + (a_rot * exitLocal);
		}

		RE::NiPoint3 PushOutOfCapsule(const RE::NiPoint3& a_point, const RE::NiPoint3& a,
		                              const RE::NiPoint3& b, float a_radius)
		{
			const RE::NiPoint3 ab = b - a;
			const float lenSq = ab.SqrLength();
			float t = 0.0f;
			if (lenSq > 1e-6f) {
				t = std::clamp((a_point - a).Dot(ab) / lenSq, 0.0f, 1.0f);
			}
			const RE::NiPoint3 closest = a + ab * t;
			RE::NiPoint3 d = a_point - closest;
			const float dist = d.Length();
			if (dist >= a_radius) {
				return a_point;
			}
			if (dist < 1e-4f) {
				return closest + RE::NiPoint3{ 0.0f, a_radius, 0.0f };
			}
			return closest + d * (a_radius / dist);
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
		const char* const kSpineLowNames[] = {
			"NPC Spine1 [Spn1]",
			"NPC Spine1",
			"Bip01 Spine1",
			"NPC Spine [Spn0]",
			"NPC Pelvis [Pelv]"
		};
		const char* const kSpineHighNames[] = {
			"NPC Neck [Neck]",
			"NPC Neck",
			"Bip01 Neck",
			"NPC Spine2 [Spn2]",
			"NPC Spine2"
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
}

namespace BME
{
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
			if (smoothCamVersion_ >= SmoothCamAPI::InterfaceVersion::V2) {
				static_cast<SmoothCamAPI::IVSmoothCam2*>(smoothCam_)->RequestInterpolatorUpdates(handle, true);
			}
			SKSE::log::info("[BeMyEyes] SmoothCam camera control acquired");
		}
	}

	void CameraController::ResetRuntimeState()
	{
		ReleaseSmoothCamControl();
		hasFov_ = false;
		hasTime_ = false;
		fovCurrent_ = settings_.baseFOV;
		RestoreBody(nullptr);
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
		// FirstPersonState so the camera never passes inside the body.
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
		fpState->dampeningOffset = { 0.0f, 0.0f, 0.0f };
		fpState->lastFrameSpringVelocity = { 0.0f, 0.0f, 0.0f };
		if (settings_.disableAutoVanity) {
			playerCamera->allowAutoVanityMode = false;
		}

		// ---- body visibility (see your own body in first person) ----
		ApplyBodyVisibility(player, bodyNode);

		// ---- native first-person rotation: zero latency, no smoothing, no artificial roll ----
		RE::NiQuaternion targetQuat{ 1.0f, 0.0f, 0.0f, 0.0f };
		if (!ComputeRotation(fpState, player, targetQuat)) {
			return;
		}
		const RE::NiMatrix3 rotation = QuatToMatrix(targetQuat);

		// ---- native first-person eye position (driven by engine root motion) ----
		// FirstPersonState::Update already follows height, crouch, sit, swim, jump and
		// high heels. Using it verbatim keeps look/movement response instantaneous.
		const auto actorPos = player->GetPosition();
		RE::NiPoint3 rawAnchor = cameraRoot->local.translate;
		if (!std::isfinite(rawAnchor.x) || !std::isfinite(rawAnchor.y) || !std::isfinite(rawAnchor.z)) {
			rawAnchor = actorPos;
		}

		bool jumping = false;
		if (auto* controller = player->GetCharController()) {
			jumping = controller->flags.all(RE::CHARACTER_FLAGS::kJumping);
		}
		if (jumping) {
			rawAnchor.z += settings_.jumpEyeOffset;
		}

		// ---- body collision shell: keep the camera outside the body mesh ----
		float pushOut = 0.0f;
		const RE::NiPoint3 cameraPosition = ResolveBodyCollision(player, bodyNode, rawAnchor, rotation, pushOut);

		// ---- first-person arms/weapon stay glued to the gimbal view ----
		SyncFirstPersonModel(player, cameraPosition);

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

		// ---- near plane: small enough to see the body up close ----
		if (settings_.adjustNearPlane && cameraRoot->children.size() > 0) {
			if (auto* niCamera = reinterpret_cast<RE::NiCamera*>(cameraRoot->children[0].get())) {
				const float forwardZ = rotation.entry[1][2];  // row-vector: camera local +Y maps to row 1
				const float lookingDown = std::clamp(-forwardZ, 0.0f, 1.0f);
				const float nearDist = settings_.nearDefault + (settings_.nearLookingDown - settings_.nearDefault) * (lookingDown * lookingDown);
				niCamera->GetRuntimeData2().viewFrustum.fNear = nearDist;
			}
		}

		// ---- commit gimbal transform ----
		cameraRoot->local.rotate = rotation;
		cameraRoot->local.translate = cameraPosition;
		RE::NiUpdateData updateData{};
		updateData.time = 0.0f;
		updateData.flags = RE::NiUpdateData::Flag::kDirty;
		cameraRoot->Update(updateData);

		if (settings_.debugLog && (frameCount_ % 120) == 0) {
			SKSE::log::info("[BeMyEyes] fp=({:.1f},{:.1f},{:.1f}) actorZ={:.2f} raw=({:.1f},{:.1f},{:.1f}) push={:.2f} head={} fov={:.2f} jump={}",
				cameraPosition.x, cameraPosition.y, cameraPosition.z, actorPos.z,
				rawAnchor.x, rawAnchor.y, rawAnchor.z, pushOut,
				head_.node ? 1 : 0, fovCurrent_, jumping);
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

	RE::NiAVObject* CameraController::FindHeadNode(RE::NiNode* a_body) const
	{
		if (!a_body) {
			return nullptr;
		}
		if (auto* exact = FindInBody(a_body, kHeadNames, ArrayCount(kHeadNames))) {
			return exact;
		}
		// Fuzzy fallback: modded / non-human skeletons may rename the head node.
		auto fuzzy = [](auto&& self, RE::NiNode* a_node, int a_depth) -> RE::NiAVObject* {
			if (!a_node || a_depth > 96) {
				return nullptr;
			}
			const auto name = LowerAscii(a_node->name.c_str());
			if (name.find("[head]") != std::string::npos ||
			    name.find("npc head") != std::string::npos ||
			    name == "head" || name == "npchead") {
				return a_node;
			}
			for (std::uint32_t i = 0; i < a_node->children.size(); ++i) {
				auto* child = a_node->children[i].get();
				if (auto* found = self(self, child ? child->AsNode() : nullptr, a_depth + 1)) {
					return found;
				}
			}
			return nullptr;
		};
		if (auto* found = fuzzy(fuzzy, a_body, 0)) {
			return found;
		}
		// Last resort: walk up from the eye bone.
		if (auto* eyeNode = FindNodeRecursive(a_body, "NPCEyeBone", 0)) {
			for (RE::NiAVObject* p = eyeNode->parent; p; p = p->parent) {
				if (NameContains(p, "head")) {
					return p;
				}
			}
		}
		return nullptr;
	}

	void CameraController::HideSubtree(RE::NiAVObject* a_node)
	{
		if (!a_node) {
			return;
		}
		auto visit = [&](auto&& self, RE::NiAVObject* a_cur, int a_depth) -> void {
			if (!a_cur || a_depth > 96) {
				return;
			}
			if (hiddenSubtree_.find(a_cur) == hiddenSubtree_.end()) {
				hiddenSubtree_.emplace(a_cur, a_cur->local.scale);
			}
			a_cur->GetFlags().set(RE::NiAVObject::Flag::kHidden);
			if (a_cur->local.scale > 0.0015f) {
				a_cur->local.scale = 0.001f;
			}
			if (auto* node = a_cur->AsNode()) {
				for (std::uint32_t i = 0; i < node->children.size(); ++i) {
					self(self, node->children[i].get(), a_depth + 1);
				}
			}
		};
		visit(visit, a_node, 0);
	}

	void CameraController::DumpBodyNodesOnce(RE::NiNode* a_body)
	{
		if (!settings_.debugLog || dumpedBodyNodes_) {
			return;
		}
		dumpedBodyNodes_ = true;
		std::uint32_t total = 0;
		auto visit = [&](auto&& self, RE::NiNode* a_node, int a_depth) -> void {
			if (!a_node || a_depth > 96 || total >= 160) {
				return;
			}
			const auto name = LowerAscii(a_node->name.c_str());
			if (total < 40 || name.find("head") != std::string::npos ||
			    name.find("eye") != std::string::npos || name.find("hair") != std::string::npos ||
			    name.find("ear") != std::string::npos || name.find("spine") != std::string::npos) {
				SKSE::log::info("[BeMyEyes] node[{}] '{}' depth={} scale={:.4f}",
					total, a_node->name.c_str(), a_depth, a_node->local.scale);
			}
			++total;
			for (std::uint32_t i = 0; i < a_node->children.size(); ++i) {
				auto* child = a_node->children[i].get();
				if (child) {
					self(self, child->AsNode(), a_depth + 1);
				}
			}
		};
		visit(visit, a_body, 0);
		SKSE::log::info("[BeMyEyes] body node dump complete, total={}", total);
	}

	void CameraController::ResetBodyCache()
	{
		body3D_ = nullptr;
		head_ = {};
		leftArm_ = {};
		rightArm_ = {};
		spineLow_ = {};
		spineHigh_ = {};
		hiddenAttachments_.clear();
		hiddenSubtree_.clear();
		fp3D_ = nullptr;
	}

	void CameraController::RestoreBody(RE::PlayerCharacter* a_player)
	{
		const bool sameBody = body3D_ && (!a_player || a_player->Get3D(false) == body3D_);
		if (sameBody) {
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
			restoreNode(spineLow_);
			restoreNode(spineHigh_);
			for (const auto& [node, scale] : hiddenAttachments_) {
				if (node) {
					node->local.scale = scale;
					node->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
				}
			}
			for (const auto& [node, scale] : hiddenSubtree_) {
				if (node) {
					node->local.scale = scale;
					node->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
				}
			}
			if (fp3D_) {
				fp3D_->local.translate = fpOriginalTranslate_;
			}
		}
		ResetBodyCache();
	}

	void CameraController::ApplyBodyVisibility(RE::PlayerCharacter* a_player, RE::NiNode* a_body)
	{
		if (body3D_ != a_body) {
			// New 3D model: drop cached pointers without touching the old (possibly freed) nodes.
			ResetBodyCache();
			body3D_ = a_body;
		}

		auto cacheNode = [&](SavedNode& a_saved, const char* const* a_names, std::size_t a_count) {
			if (!a_saved.searched) {
				a_saved.searched = true;
				a_saved.node = FindInBody(a_body, a_names, a_count);
				if (a_saved.node) {
					a_saved.originalScale = a_saved.node->local.scale;
				}
			}
		};
		auto hideNode = [](const SavedNode& a_saved, bool a_hide) {
			if (!a_saved.node) {
				return;
			}
			if (a_hide) {
				a_saved.node->GetFlags().set(RE::NiAVObject::Flag::kHidden);
				if (a_saved.node->local.scale > 0.0015f) {
					a_saved.node->local.scale = 0.001f;
				}
			} else {
				a_saved.node->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
				if (a_saved.node->local.scale < 0.0015f) {
					a_saved.node->local.scale = a_saved.originalScale;
				}
			}
		};

		if (!head_.searched) {
			head_.searched = true;
			head_.node = FindHeadNode(a_body);
			if (head_.node) {
				head_.originalScale = head_.node->local.scale;
				if (settings_.debugLog) {
					SKSE::log::info("[BeMyEyes] head node resolved: '{}'", head_.node->name.c_str());
				}
			}
		}
		cacheNode(leftArm_, kLeftArmNames, ArrayCount(kLeftArmNames));
		cacheNode(rightArm_, kRightArmNames, ArrayCount(kRightArmNames));
		cacheNode(spineLow_, kSpineLowNames, ArrayCount(kSpineLowNames));
		cacheNode(spineHigh_, kSpineHighNames, ArrayCount(kSpineHighNames));
		DumpBodyNodesOnce(a_body);

		if (settings_.showBody) {
			a_body->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
			// Hide the entire head subtree (skull, hair, ears, helmets, face jewelry).
			// This is what keeps the camera from ever seeing inside the head mesh.
			if (settings_.hideHead) {
				HideSubtree(head_.node);
			}
			hideNode(leftArm_, settings_.hideThirdPersonArms);
			hideNode(rightArm_, settings_.hideThirdPersonArms);

			// Hair/helmets/ears are separate biped part clones. Equipment can change while
			// in first person, so re-scan these slots every frame.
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
					std::vector<RE::NiAVObject*> active;
					for (auto slot : kHeadSlots) {
						auto* part = biped->objects[slot].partClone.get();
						if (!part) {
							continue;
						}
						active.push_back(part);
						if (hiddenAttachments_.find(part) == hiddenAttachments_.end()) {
							hiddenAttachments_.emplace(part, part->local.scale);
						}
						part->GetFlags().set(RE::NiAVObject::Flag::kHidden);
						if (part->local.scale > 0.0015f) {
							part->local.scale = 0.001f;
						}
					}
					// Drop stale pointers for unequipped parts (their NiAVObject may be freed).
					for (auto it = hiddenAttachments_.begin(); it != hiddenAttachments_.end();) {
						if (std::find(active.begin(), active.end(), it->first) == active.end()) {
							it = hiddenAttachments_.erase(it);
						} else {
							++it;
						}
					}
				}
			}
		}
	}

	void CameraController::SyncFirstPersonModel(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_cameraPos)
	{
		// Bind vanilla first-person arms/weapon to the gimbal anchor so first-person
		// action animations never drift away from the view. The third-person body stays
		// at its real world position, keeping its own animations/world alignment intact.
		auto* fp3D = a_player->Get3D(true);
		auto* fpNode = fp3D ? fp3D->AsNode() : nullptr;
		if (!fpNode) {
			return;
		}
		if (fp3D_ != fpNode) {
			fp3D_ = fpNode;
			fpOriginalTranslate_ = fpNode->local.translate;
		}
		fpNode->fadeAmount = 1.0f;
		fpNode->GetFlags().reset(RE::NiAVObject::Flag::kHidden);

		const RE::NiPoint3 local = fpNode->parent ?
			(fpNode->parent->world.Invert() * a_cameraPos) : a_cameraPos;
		if (std::isfinite(local.x) && std::isfinite(local.y) && std::isfinite(local.z)) {
			fpNode->local.translate = local;
			RE::NiUpdateData updateData{};
			updateData.flags = RE::NiUpdateData::Flag::kDirty;
			fpNode->Update(updateData);
		}
	}

	RE::NiPoint3 CameraController::ResolveBodyCollision(RE::PlayerCharacter* a_player, RE::NiNode* a_body,
	                                                     const RE::NiPoint3& a_cam,
	                                                     const RE::NiMatrix3& a_viewRot,
	                                                     float& a_pushOut) const
	{
		(void)a_viewRot;
		a_pushOut = 0.0f;
		if (!settings_.bodyCollision || !head_.node || !a_body) {
			return a_cam;
		}

		const float scale = std::clamp(a_body->world.scale, 0.1f, 10.0f);
		const float margin = settings_.bodyCollisionMargin * scale;
		RE::NiPoint3 out = a_cam;

		// 1) Torso capsule (top kept below the neck so the eye is never displaced).
		if (spineLow_.node && spineHigh_.node) {
			const RE::NiPoint3 top = spineHigh_.node->world.translate - RE::NiPoint3{ 0.0f, 0.0f, 8.0f * scale };
			out = PushOutOfCapsule(out, spineLow_.node->world.translate, top,
			                       settings_.torsoRadius * scale + margin);
		}

		// 2) Head shell: the skull sits behind the eye; only push if the camera is
		//    actually inside this volume (e.g. during a transition or odd animation).
		const auto& headRot = head_.node->world.rotate;
		const RE::NiPoint3 skullCenter = head_.node->world.translate +
			(headRot * RE::NiPoint3{ 0.0f, -6.0f * scale, 10.0f * scale });
		const RE::NiPoint3 radii{
			(settings_.headRadiusSide + settings_.bodyCollisionMargin) * scale,
			(settings_.headRadiusForward + settings_.bodyCollisionMargin) * scale,
			(settings_.headRadiusUp + settings_.bodyCollisionMargin) * scale
		};
		out = PushOutOfEllipsoid(out, skullCenter, headRot, radii);

		// Cap total displacement so a nearby wall is never punched through.
		RE::NiPoint3 delta = out - a_cam;
		float dist = delta.Length();
		if (dist > settings_.maxCollisionPush) {
			delta *= (settings_.maxCollisionPush / dist);
			out = a_cam + delta;
			dist = settings_.maxCollisionPush;
		}
		a_pushOut = dist;
		return out;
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

	bool CameraController::ComputeRotation(RE::FirstPersonState* a_state, RE::PlayerCharacter* a_player,
	                                        RE::NiQuaternion& a_out) const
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

		if (settings_.zeroAnimationSway && a_state->firstPersonCameraObj) {
			// Feed GetRotation a yaw-only camera object: the engine then returns
			// the pure look direction with no animation-driven head sway.
			auto* camObj = a_state->firstPersonCameraObj;
			const RE::NiMatrix3 saved = camObj->world.rotate;
			camObj->world.rotate.SetEulerAnglesXYZ(0.0f, 0.0f, a_player->GetAngleZ());
			getRotation(a_state, &a_out);
			camObj->world.rotate = saved;
		} else {
			getRotation(a_state, &a_out);
		}
		return true;
	}
}
