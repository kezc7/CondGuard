// SPDX-License-Identifier: GPL-3.0-or-later
#include "CondGuard/ConfigParser.h"
#include "Plugin/ConditionHooks.h"
#include "Plugin/EventInvalidator.h"

#ifndef NOMINMAX
#	define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <memory>

namespace
{
	condguard::Config                     g_config{};
	std::chrono::steady_clock::time_point g_lastPeriodicLog{};

	void InitializeLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) {
			SKSE::stl::report_and_fail("CondGuard: Failed to resolve SKSE log directory."sv);
		}
		*path /= "CondGuard.log"sv;

		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("global log"s, std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);

		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v"s);
		logger::info("CondGuard v1.0.0 (GPL-3.0-or-later)");
	}

	std::filesystem::path ResolveConfigPath()
	{
		std::array<wchar_t, MAX_PATH> exePath{};
		const DWORD                   len = ::GetModuleFileNameW(nullptr, exePath.data(), static_cast<DWORD>(exePath.size()));
		if (len > 0 && len < exePath.size()) {
			return std::filesystem::path{ exePath.data(), exePath.data() + len }.parent_path() /
			       L"Data" / L"SKSE" / L"Plugins" / L"CondGuard.ini";
		}
		return std::filesystem::path{ L"Data\\SKSE\\Plugins\\CondGuard.ini" };
	}

	void MaybeLogPeriodicTelemetry(const char* a_reason, bool a_force)
	{
		const auto now = std::chrono::steady_clock::now();
		if (a_force || g_config.telemetryIntervalSeconds == 0) {
			g_lastPeriodicLog = now;
			condguard::hooks::LogTelemetry(a_reason);
			return;
		}

		const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - g_lastPeriodicLog).count();
		if (elapsed >= static_cast<std::int64_t>(g_config.telemetryIntervalSeconds)) {
			g_lastPeriodicLog = now;
			condguard::hooks::LogTelemetry(a_reason);
		}
	}

	void MessageHandler(SKSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg) {
			return;
		}

		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			condguard::hooks::Install(g_config);
			if (g_config.mode != condguard::OperatingMode::Disabled) {
				condguard::events::Register();
				condguard::hooks::GetEngine().SetGameplayActive(true);
			}
			g_lastPeriodicLog = std::chrono::steady_clock::now();
			logger::info("kDataLoaded complete; CondGuard ready.");
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
			condguard::hooks::GetEngine().SetGameplayActive(false);
			MaybeLogPeriodicTelemetry("kPreLoadGame", false);
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
			condguard::hooks::GetEngine().BumpAllDomains();
			condguard::hooks::GetEngine().SetGameplayActive(a_msg->data != nullptr);
			MaybeLogPeriodicTelemetry("kPostLoadGame", true);
			break;
		case SKSE::MessagingInterface::kNewGame:
			condguard::hooks::GetEngine().BumpAllDomains();
			condguard::hooks::GetEngine().SetGameplayActive(true);
			MaybeLogPeriodicTelemetry("kNewGame", true);
			break;
		case SKSE::MessagingInterface::kSaveGame:
			MaybeLogPeriodicTelemetry("kSaveGame", false);
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	if (!a_skse || a_skse->IsEditor()) {
		return false;
	}

	SKSE::Init(a_skse);
	InitializeLog();

	const auto runtime = a_skse->RuntimeVersion();
	logger::info("Loaded on Skyrim runtime {}.{}.{}.{}", runtime.major(), runtime.minor(), runtime.patch(), runtime.build());

	const auto configPath = ResolveConfigPath();
	if (std::filesystem::exists(configPath)) {
		g_config = condguard::LoadConfigFromFile(configPath);
		logger::info("Loaded configuration from {}", configPath.string());
	} else {
		g_config = condguard::Config{};
		logger::info("Configuration file not found at {}; using defaults (sMode=Active).", configPath.string());
	}

	if (const auto* messaging = SKSE::GetMessagingInterface()) {
		if (!messaging->RegisterListener(MessageHandler)) {
			logger::error("Failed to register SKSE messaging listener.");
			return false;
		}
	} else {
		logger::error("SKSE messaging interface unavailable.");
		return false;
	}

	return true;
}
