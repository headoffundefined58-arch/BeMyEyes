#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include "CameraController.h"
#include "Settings.h"
#include "SmoothCamAPI.h"

#include "RE/Skyrim.h"
#include "SKSE/SKSE.h"

#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/spdlog.h>

#include <exception>
#include <filesystem>
#include <string>
#include <vector>

namespace
{
	std::string GetPluginDirectory()
	{
		HMODULE module = nullptr;
		if (GetModuleHandleExW(
				GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCWSTR>(&GetPluginDirectory),
				&module)) {
			wchar_t buffer[MAX_PATH]{};
			if (GetModuleFileNameW(module, buffer, MAX_PATH) > 0) {
				std::error_code ec;
				const auto dir = std::filesystem::path(buffer).parent_path();
				return dir.string();
			}
		}
		return {};
	}

	void SetupLogging(const std::string& a_pluginDir)
	{
		try {
			const auto logPath = std::filesystem::path(a_pluginDir) / L"BeMyEyes.log";
			auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logPath.string(), true);
			auto logger = std::make_shared<spdlog::logger>("BeMyEyes", sink);
			logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
			logger->flush_on(spdlog::level::info);
			spdlog::set_default_logger(logger);
		} catch (...) {
			// Logging is best-effort only.
		}
	}

	BME::Settings g_settings{};
	bool           g_conflictDisabled = false;
	std::vector<std::wstring> g_conflicts{};

	bool DetectConflicts()
	{
		g_conflicts.clear();
		for (const auto& dll : g_settings.conflictDLLs) {
			if (GetModuleHandleW(dll.c_str()) != nullptr) {
				g_conflicts.push_back(dll);
			}
		}
		if (g_conflicts.empty()) {
			return false;
		}
		for (const auto& dll : g_conflicts) {
			SKSE::log::warn("[BeMyEyes] conflicting first-person camera module loaded: {}", std::string(dll.begin(), dll.end()));
		}
		return true;
	}

	void ShowConflictNotificationOnce()
	{
		try {
			RE::DebugNotification("Be My Eyes: 检测到其他第一人称相机模组，插件已自动停用。");
		} catch (...) {
		}
	}

	void OnSKSEMessage(SKSE::MessagingInterface::Message* a_message)
	{
		if (!a_message) {
			return;
		}
		auto& controller = BME::CameraController::Get();

		try {
			switch (a_message->type) {
			case SKSE::MessagingInterface::kPostLoad:
				{
					if (auto* messaging = SKSE::GetMessagingInterface()) {
						SmoothCamAPI::RegisterInterfaceLoaderCallback(messaging, [](void* a_interface, SmoothCamAPI::InterfaceVersion a_version) {
							BME::CameraController::Get().SetSmoothCamInterface(a_interface, a_version);
						});
					}
					break;
				}
			case SKSE::MessagingInterface::kPostPostLoad:
				{
					if (auto* messaging = SKSE::GetMessagingInterface()) {
						if (SmoothCamAPI::RequestInterface(messaging)) {
							SKSE::log::info("[BeMyEyes] requested SmoothCam API interface");
						}
					}
					break;
				}
			case SKSE::MessagingInterface::kDataLoaded:
				{
					const bool conflict = DetectConflicts();
					if (conflict && g_settings.autoDisableOnConflict) {
						g_conflictDisabled = true;
						controller.SetDisabledByConflict(true);
						SKSE::log::warn("[BeMyEyes] auto-disabled because another first-person camera mod is active");
					} else if (!conflict) {
						controller.SetSettings(g_settings);
						controller.Install();
					}
					break;
				}
			case SKSE::MessagingInterface::kNewGame:
			case SKSE::MessagingInterface::kPostLoadGame:
				{
					controller.ResetRuntimeState();
					if (g_conflictDisabled) {
						ShowConflictNotificationOnce();
					} else if (!controller.IsInstalled()) {
						controller.SetSettings(g_settings);
						controller.Install();
					}
					break;
				}
			default:
				break;
			}
		} catch (...) {
			// Exceptions must never cross into SKSE / the engine.
		}
	}
}

SKSEPluginInfo(
	.Version = SKSE::PluginDeclaration::VersionNumber{ 1, 0, 0, 0 },
	.Name = "Be My Eyes",
	.Author = "Lain",
	.SupportEmail = "",
	.RuntimeCompatibility = SKSE::PluginDeclaration::RuntimeCompatibility(SKSE::VersionIndependence::AddressLibrary));

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);

	const auto pluginDir = GetPluginDirectory();
	SetupLogging(pluginDir);
	SKSE::log::info("[BeMyEyes] loading, pluginDir='{}'", pluginDir);

	try {
		const auto iniPath = (std::filesystem::path(pluginDir) / L"BeMyEyes.ini").string();
		if (!BME::LoadSettings(iniPath, g_settings)) {
			SKSE::log::warn("[BeMyEyes] ini not found at '{}', using built-in defaults", iniPath);
		}
		SKSE::log::info("[BeMyEyes] config: enabled={} baseFOV={:.1f} [{:.1f},{:.1f}] lightRange={:.1f} eyeRatio={:.3f} sneak={:.2f} swim={:.2f} sit={:.2f} showBody={} zeroSway={} nearPlane={} raceEntries={}",
			g_settings.enabled, g_settings.baseFOV, g_settings.minFOV, g_settings.maxFOV, g_settings.lightFOVRange,
			g_settings.eyeHeightRatio, g_settings.sneakEyeRatio, g_settings.swimEyeRatio, g_settings.sitEyeRatio,
			g_settings.showBody, g_settings.zeroAnimationSway, g_settings.adjustNearPlane, g_settings.raceFOV.size());
	} catch (...) {
		SKSE::log::error("[BeMyEyes] failed to load config, using defaults");
	}

	BME::CameraController::Get().SetSettings(g_settings);

	// Reserve trampoline space for the PlayerCamera::Update call-site hook.
	try {
		SKSE::AllocTrampoline(128);
	} catch (...) {
		SKSE::log::error("[BeMyEyes] failed to allocate SKSE trampoline");
	}

	if (auto* messaging = SKSE::GetMessagingInterface()) {
		messaging->RegisterListener(OnSKSEMessage);
	} else {
		SKSE::log::error("[BeMyEyes] messaging interface unavailable; plugin will stay idle");
	}

	return true;
}
