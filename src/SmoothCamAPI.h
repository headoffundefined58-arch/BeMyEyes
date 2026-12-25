// SmoothCam public modder API (copied from mwilsnd/SkyrimSE-SmoothCam,
// SmoothCam/include/SmoothCamAPI.h). Header explicitly permits copying
// into third-party projects. Only SMOOTHCAM_API_COMMONLIB is supported here.
#pragma once

#include <cstdint>
#include <cstring>
#include <functional>

#include "RE/A/Actor.h"
#include "RE/N/NiCamera.h"
#include "RE/N/NiPoint3.h"
#include "RE/T/TESObjectREFR.h"
#include "SKSE/SKSE.h"

#if !defined(SMOOTHCAM_API_COMMONLIB)
#define SMOOTHCAM_API_COMMONLIB
#endif
#if defined(SMOOTHCAM_API_SKSE) && defined(SMOOTHCAM_API_COMMONLIB)
static_assert(0, "SmoothCamAPI: Define one of the API backends, not both.");
#endif

#define SMOOTHCAM_API_LOGGER SKSE::log::info

namespace SmoothCamAPI
{
	constexpr const auto SmoothCamPluginName = "SmoothCam";

	using PluginHandle = SKSE::PluginHandle;
	using Actor = RE::Actor;
	using TESObjectREFR = RE::TESObjectREFR;
	using NiCamera = RE::NiCamera;
	using NiPoint3 = RE::NiPoint3;

	enum class InterfaceVersion : std::uint8_t
	{
		V1,
		V2,
		V3
	};

	enum class APIResult : std::uint8_t
	{
		OK,
		NotOwner,
		MustKeep,
		AlreadyGiven,
		AlreadyTaken,
		BadThread,
	};

	class IVSmoothCam1
	{
	public:
		virtual unsigned long GetSmoothCamThreadId() const noexcept = 0;
		virtual APIResult RequestCameraControl(PluginHandle myPluginHandle) noexcept = 0;
		virtual APIResult RequestCrosshairControl(PluginHandle myPluginHandle, bool restoreDefaults = true) noexcept = 0;
		virtual APIResult RequestStealthMeterControl(PluginHandle myPluginHandle, bool restoreDefaults = true) noexcept = 0;
		virtual PluginHandle GetCameraOwner() const noexcept = 0;
		virtual PluginHandle GetCrosshairOwner() const noexcept = 0;
		virtual PluginHandle GetStealthMeterOwner() const noexcept = 0;
		virtual APIResult ReleaseCameraControl(PluginHandle myPluginHandle) noexcept = 0;
		virtual APIResult ReleaseCrosshairControl(PluginHandle myPluginHandle) noexcept = 0;
		virtual APIResult ReleaseStealthMeterControl(PluginHandle myPluginHandle) noexcept = 0;
	};

	class IVSmoothCam2 : public IVSmoothCam1
	{
	public:
		virtual NiPoint3 GetLastCameraPosition() const noexcept = 0;
		virtual APIResult RequestInterpolatorUpdates(PluginHandle myPluginHandle, bool allowUpdates) noexcept = 0;
		virtual APIResult SendToGoalPosition(PluginHandle myPluginHandle, bool shouldMoveToGoal, bool moveNow = false, const Actor* ref = nullptr) noexcept = 0;
		virtual void GetGoalPosition(TESObjectREFR* ref, NiPoint3& world, NiPoint3& local) const noexcept = 0;
		virtual bool IsCameraEnabled() const noexcept = 0;
	};

	class IVSmoothCam3 : public IVSmoothCam2
	{
	public:
		virtual void EnableUnlockedHorseAim(bool enable) noexcept = 0;
	};

	struct PluginCommand
	{
		enum class Type : std::uint8_t
		{
			RequestInterface,
		};
		std::uint32_t header = 0x9007CA50;
		Type          type;
		void*         commandStructure = nullptr;
	};

	struct InterfaceRequest
	{
		InterfaceVersion interfaceVersion;
	};

	struct PluginResponse
	{
		enum class Type : std::uint8_t
		{
			Error,
			InterfaceProvider,
		};
		Type  type;
		void* responseData = nullptr;
	};

	struct InterfaceContainer
	{
		void*            interfaceInstance = nullptr;
		InterfaceVersion interfaceVersion;
	};

	using InterfaceLoaderCallback = std::function<void(void*, InterfaceVersion)>;

	[[nodiscard]] inline bool RequestInterface(
		const SKSE::MessagingInterface* a_messaging,
		InterfaceVersion                a_version = InterfaceVersion::V3) noexcept
	{
		InterfaceRequest req{};
		req.interfaceVersion = a_version;
		PluginCommand cmd{};
		cmd.type = PluginCommand::Type::RequestInterface;
		cmd.commandStructure = &req;
		return a_messaging->Dispatch(0, &cmd, sizeof(PluginCommand), SmoothCamPluginName);
	}

	[[nodiscard]] inline bool RegisterInterfaceLoaderCallback(
		const SKSE::MessagingInterface* a_messaging,
		InterfaceLoaderCallback&&       a_callback) noexcept
	{
		static InterfaceLoaderCallback storedCallback = std::move(a_callback);
		return a_messaging->RegisterListener(SmoothCamPluginName, [](SKSE::MessagingInterface::Message* msg) {
			if (msg->sender && std::strcmp(msg->sender, SmoothCamPluginName) != 0) {
				return;
			}
			if (msg->type != 0 || msg->dataLen != sizeof(PluginResponse)) {
				return;
			}
			const auto resp = reinterpret_cast<PluginResponse*>(msg->data);
			switch (resp->type) {
			case PluginResponse::Type::InterfaceProvider:
				{
					const auto container = reinterpret_cast<InterfaceContainer*>(resp->responseData);
					if (container) {
						storedCallback(container->interfaceInstance, container->interfaceVersion);
					}
				}
				break;
			case PluginResponse::Type::Error:
				SKSE::log::warn("[BeMyEyes] SmoothCam API: error obtaining interface");
				break;
			default:
				break;
			}
		});
	}
}
