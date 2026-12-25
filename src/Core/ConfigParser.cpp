// SPDX-License-Identifier: GPL-3.0-or-later
#include "CondGuard/ConfigParser.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <iterator>
#include <string>

namespace condguard
{
	namespace
	{
		[[nodiscard]] std::string_view Trim(std::string_view a_sv) noexcept
		{
			while (!a_sv.empty() && std::isspace(static_cast<unsigned char>(a_sv.front()))) {
				a_sv.remove_prefix(1);
			}
			while (!a_sv.empty() && std::isspace(static_cast<unsigned char>(a_sv.back()))) {
				a_sv.remove_suffix(1);
			}
			return a_sv;
		}

		[[nodiscard]] std::string ToLowerAscii(std::string_view a_sv)
		{
			std::string out;
			out.reserve(a_sv.size());
			for (const char c : a_sv) {
				out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
			}
			return out;
		}

		[[nodiscard]] bool ParseBool(std::string_view a_value, bool a_fallback) noexcept
		{
			const auto lower = ToLowerAscii(Trim(a_value));
			if (lower == "1" || lower == "true" || lower == "yes" || lower == "on") {
				return true;
			}
			if (lower == "0" || lower == "false" || lower == "no" || lower == "off") {
				return false;
			}
			return a_fallback;
		}

		[[nodiscard]] std::uint32_t ParseUintClamped(
			std::string_view a_value,
			std::uint32_t    a_fallback,
			std::uint32_t    a_min,
			std::uint32_t    a_max) noexcept
		{
			const auto    trimmed = Trim(a_value);
			std::uint32_t parsed = 0;
			const auto    res = std::from_chars(trimmed.data(), trimmed.data() + trimmed.size(), parsed);
			if (res.ec != std::errc{} || res.ptr != trimmed.data() + trimmed.size()) {
				return a_fallback;
			}
			return std::clamp(parsed, a_min, a_max);
		}

		[[nodiscard]] OperatingMode ParseMode(std::string_view a_value, OperatingMode a_fallback) noexcept
		{
			const auto lower = ToLowerAscii(Trim(a_value));
			if (lower == "disabled" || lower == "off" || lower == "0") {
				return OperatingMode::Disabled;
			}
			if (lower == "diagnostic" || lower == "diag" || lower == "1") {
				return OperatingMode::Diagnostic;
			}
			if (lower == "active" || lower == "on" || lower == "2") {
				return OperatingMode::Active;
			}
			return a_fallback;
		}
	}

	Config ParseConfig(std::string_view a_text)
	{
		Config cfg{};

		// Strip optional UTF-8 BOM.
		if (a_text.size() >= 3 &&
			static_cast<unsigned char>(a_text[0]) == 0xEF &&
			static_cast<unsigned char>(a_text[1]) == 0xBB &&
			static_cast<unsigned char>(a_text[2]) == 0xBF) {
			a_text.remove_prefix(3);
		}

		std::size_t pos = 0;
		while (pos <= a_text.size()) {
			const auto       nl = a_text.find('\n', pos);
			const auto       end = (nl == std::string_view::npos) ? a_text.size() : nl;
			std::string_view line = Trim(a_text.substr(pos, end - pos));
			pos = (nl == std::string_view::npos) ? (a_text.size() + 1) : (nl + 1);

			if (line.empty() || line.front() == ';' || line.front() == '#' || line.front() == '[') {
				continue;
			}

			const auto commentPos = std::min(line.find(';'), line.find('#'));
			if (commentPos != std::string_view::npos) {
				line = Trim(line.substr(0, commentPos));
			}

			const auto eq = line.find('=');
			if (eq == std::string_view::npos) {
				continue;
			}

			const auto key = ToLowerAscii(Trim(line.substr(0, eq)));
			const auto value = Trim(line.substr(eq + 1));

			if (key == "smode") {
				cfg.mode = ParseMode(value, cfg.mode);
			} else if (key == "benableframecoherence") {
				cfg.enableFrameCoherence = ParseBool(value, cfg.enableFrameCoherence);
			} else if (key == "ucalibrationsamples") {
				cfg.calibrationSamples = ParseUintClamped(value, cfg.calibrationSamples, 0, 512);
			} else if (key == "uverifyeveryn") {
				cfg.verifyEveryN = ParseUintClamped(value, cfg.verifyEveryN, 0, 1000000);
			} else if (key == "umaxmismatchesperfunction") {
				cfg.maxMismatchesPerFunction = ParseUintClamped(value, cfg.maxMismatchesPerFunction, 1, 100);
			} else if (key == "utelemetryintervalseconds") {
				cfg.telemetryIntervalSeconds = ParseUintClamped(value, cfg.telemetryIntervalSeconds, 0, 3600);
			} else if (key.starts_with("benable")) {
				const std::string_view suffix{ key.data() + 7, key.size() - 7 };
				for (std::size_t i = 0; i < kFuncCount; ++i) {
					if (ToLowerAscii(kCondFuncSpecs[i].name) == suffix) {
						cfg.functionEnabled[i] = ParseBool(value, cfg.functionEnabled[i]);
						break;
					}
				}
			}
		}

		return cfg;
	}

	Config LoadConfigFromFile(const std::filesystem::path& a_path)
	{
		std::ifstream file(a_path, std::ios::binary);
		if (!file.is_open()) {
			return Config{};
		}
		std::string content{
			std::istreambuf_iterator<char>(file),
			std::istreambuf_iterator<char>()
		};
		return ParseConfig(content);
	}
}
