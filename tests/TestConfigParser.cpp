// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch_test_macros.hpp>

#include "CondGuard/ConfigParser.h"

#include <filesystem>
#include <fstream>

using namespace condguard;

TEST_CASE("ParseConfig applies defaults and parses valid INI with per-function toggles", "[ConfigParser]")
{
	const std::string_view ini =
		"\xEF\xBB\xBF"
		"; Comment\n"
		"[General]\n"
		"sMode = Diagnostic # inline\n"
		"bEnableFrameCoherence = false\n"
		"\n"
		"[Safety]\n"
		"uCalibrationSamples = 64\n"
		"uVerifyEveryN = 256\n"
		"uMaxMismatchesPerFunction = 4\n"
		"\n"
		"[Functions]\n"
		"bEnableGetItemCount = no\n"
		"bEnableIsInList = 1\n"
		"bEnableHasPerk = off\n"
		"\n"
		"[Telemetry]\n"
		"uTelemetryIntervalSeconds = 90\n";

	const Config cfg = ParseConfig(ini);
	CHECK(cfg.mode == OperatingMode::Diagnostic);
	CHECK_FALSE(cfg.enableFrameCoherence);
	CHECK(cfg.calibrationSamples == 64);
	CHECK(cfg.verifyEveryN == 256);
	CHECK(cfg.maxMismatchesPerFunction == 4);
	CHECK(cfg.telemetryIntervalSeconds == 90);
	CHECK_FALSE(cfg.functionEnabled[static_cast<std::size_t>(CondFuncId::GetItemCount)]);
	CHECK(cfg.functionEnabled[static_cast<std::size_t>(CondFuncId::IsInList)]);
	CHECK_FALSE(cfg.functionEnabled[static_cast<std::size_t>(CondFuncId::HasPerk)]);
	CHECK(cfg.functionEnabled[static_cast<std::size_t>(CondFuncId::HasKeyword)]);
}

TEST_CASE("ParseConfig clamps out-of-range numeric values", "[ConfigParser]")
{
	const std::string_view ini =
		"uCalibrationSamples = 9999\n"
		"uVerifyEveryN = 99999999\n"
		"uMaxMismatchesPerFunction = 0\n"
		"uTelemetryIntervalSeconds = 99999\n";

	const Config cfg = ParseConfig(ini);
	CHECK(cfg.calibrationSamples == 512);
	CHECK(cfg.verifyEveryN == 1000000);
	CHECK(cfg.maxMismatchesPerFunction == 1);
	CHECK(cfg.telemetryIntervalSeconds == 3600);
}

TEST_CASE("LoadConfigFromFile falls back to defaults and loads existing file", "[ConfigParser]")
{
	const auto tempDir = std::filesystem::temp_directory_path() / "CondGuardConfigTests";
	std::error_code ec;
	std::filesystem::remove_all(tempDir, ec);
	std::filesystem::create_directories(tempDir);

	const Config def = LoadConfigFromFile(tempDir / "missing.ini");
	CHECK(def.mode == OperatingMode::Active);

	const auto path = tempDir / "CondGuard.ini";
	{
		std::ofstream out(path, std::ios::binary);
		out << "[General]\nsMode = Disabled\n";
	}
	const Config loaded = LoadConfigFromFile(path);
	CHECK(loaded.mode == OperatingMode::Disabled);

	std::filesystem::remove_all(tempDir, ec);
}
