// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CondGuard/Types.h"

#include <filesystem>
#include <string_view>

namespace condguard
{
	/// Parses CondGuard INI configuration text and clamps numeric fields to safe ranges.
	[[nodiscard]] Config ParseConfig(std::string_view a_text);

	/// Loads CondGuard INI configuration from disk. Returns defaults if missing or unreadable.
	[[nodiscard]] Config LoadConfigFromFile(const std::filesystem::path& a_path);
}
