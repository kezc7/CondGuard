// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace condguard
{
	enum class OperatingMode : std::uint8_t
	{
		Disabled = 0,
		Diagnostic = 1,
		Active = 2
	};

	enum class InvalidationDomain : std::uint8_t
	{
		Structural = 0,
		Inventory = 1,
		Equip = 2,
		Magic = 3,
		Quest = 4,
		List = 5,
		Perk = 6,
		Spell = 7,
		Faction = 8,
		kCount = 9
	};

	enum class CondFuncId : std::uint8_t
	{
		GetItemCount = 0,
		IsInList = 1,
		HasKeyword = 2,
		WornHasKeyword = 3,
		WornApparelHasKeywordCount = 4,
		GetEquipped = 5,
		HasPerk = 6,
		HasMagicEffect = 7,
		HasMagicEffectKeyword = 8,
		HasSpell = 9,
		GetInFaction = 10,
		GetFactionRank = 11,
		GetStage = 12,
		GetStageDone = 13,
		GetQuestRunning = 14,
		GetIsRace = 15,
		GetIsSex = 16,
		GetIsID = 17,
		GetIsClass = 18,
		kCount = 19
	};

	inline constexpr std::size_t kFuncCount = static_cast<std::size_t>(CondFuncId::kCount);
	inline constexpr std::size_t kDomainCount = static_cast<std::size_t>(InvalidationDomain::kCount);

	struct CondFuncSpec
	{
		CondFuncId         id;
		const char*        name;
		std::uint16_t      expectedOpcodeIdx;
		InvalidationDomain domain;
		bool               defaultEnabled;
	};

	inline constexpr std::array<CondFuncSpec, kFuncCount> kCondFuncSpecs{ {
		{ CondFuncId::GetItemCount, "GetItemCount", 47, InvalidationDomain::Inventory, true },
		{ CondFuncId::IsInList, "IsInList", 372, InvalidationDomain::List, true },
		{ CondFuncId::HasKeyword, "HasKeyword", 560, InvalidationDomain::Structural, true },
		{ CondFuncId::WornHasKeyword, "WornHasKeyword", 682, InvalidationDomain::Equip, true },
		{ CondFuncId::WornApparelHasKeywordCount, "WornApparelHasKeywordCount", 722, InvalidationDomain::Equip, true },
		{ CondFuncId::GetEquipped, "GetEquipped", 182, InvalidationDomain::Equip, true },
		{ CondFuncId::HasPerk, "HasPerk", 448, InvalidationDomain::Perk, true },
		{ CondFuncId::HasMagicEffect, "HasMagicEffect", 214, InvalidationDomain::Magic, true },
		{ CondFuncId::HasMagicEffectKeyword, "HasMagicEffectKeyword", 699, InvalidationDomain::Magic, true },
		{ CondFuncId::HasSpell, "HasSpell", 264, InvalidationDomain::Spell, true },
		{ CondFuncId::GetInFaction, "GetInFaction", 71, InvalidationDomain::Faction, true },
		{ CondFuncId::GetFactionRank, "GetFactionRank", 73, InvalidationDomain::Faction, true },
		{ CondFuncId::GetStage, "GetStage", 58, InvalidationDomain::Quest, true },
		{ CondFuncId::GetStageDone, "GetStageDone", 59, InvalidationDomain::Quest, true },
		{ CondFuncId::GetQuestRunning, "GetQuestRunning", 56, InvalidationDomain::Quest, true },
		{ CondFuncId::GetIsRace, "GetIsRace", 69, InvalidationDomain::Structural, true },
		{ CondFuncId::GetIsSex, "GetIsSex", 70, InvalidationDomain::Structural, true },
		{ CondFuncId::GetIsID, "GetIsID", 72, InvalidationDomain::Structural, true },
		{ CondFuncId::GetIsClass, "GetIsClass", 68, InvalidationDomain::Structural, true },
	} };

	[[nodiscard]] constexpr const CondFuncSpec& GetFuncSpec(CondFuncId a_id) noexcept
	{
		return kCondFuncSpecs[static_cast<std::size_t>(a_id)];
	}

	enum class FuncStatus : std::uint8_t
	{
		Disabled = 0,
		Calibrating = 1,
		Verified = 2,
		AutoDisabled = 3
	};

	enum class LookupAction : std::uint8_t
	{
		Miss = 0,
		FastHit = 1,
		ShadowVerifyHit = 2,
		Bypass = 3
	};

	struct Config
	{
		OperatingMode              mode = OperatingMode::Active;
		std::uint32_t              calibrationSamples = 32;
		std::uint32_t              verifyEveryN = 512;
		std::uint32_t              maxMismatchesPerFunction = 2;
		std::uint32_t              telemetryIntervalSeconds = 60;
		bool                       enableFrameCoherence = true;
		std::array<bool, kFuncCount> functionEnabled{};

		Config() noexcept
		{
			for (std::size_t i = 0; i < kFuncCount; ++i) {
				functionEnabled[i] = kCondFuncSpecs[i].defaultEnabled;
			}
		}
	};

	struct PerFuncStats
	{
		CondFuncId    id = CondFuncId::GetItemCount;
		FuncStatus    status = FuncStatus::Disabled;
		std::uint64_t calls = 0;
		std::uint64_t fastHits = 0;
		std::uint64_t misses = 0;
		std::uint64_t shadowVerifications = 0;
		std::uint64_t mismatches = 0;
		std::uint64_t avgMissLatencyNs = 0;
		std::uint64_t estimatedSavedNs = 0;
	};

	struct AggregateStats
	{
		std::uint64_t                    totalCalls = 0;
		std::uint64_t                    totalFastHits = 0;
		std::uint64_t                    totalMisses = 0;
		std::uint64_t                    totalBypassed = 0;
		std::uint64_t                    totalVerifications = 0;
		std::uint64_t                    totalMismatches = 0;
		std::uint64_t                    totalInvalidations = 0;
		std::uint64_t                    estimatedSavedNs = 0;
		std::array<PerFuncStats, kFuncCount> perFunc{};
	};

	[[nodiscard]] constexpr const char* OperatingModeToString(OperatingMode a_mode) noexcept
	{
		switch (a_mode) {
		case OperatingMode::Disabled:
			return "Disabled";
		case OperatingMode::Diagnostic:
			return "Diagnostic";
		case OperatingMode::Active:
			return "Active";
		default:
			return "Unknown";
		}
	}

	[[nodiscard]] constexpr const char* FuncStatusToString(FuncStatus a_status) noexcept
	{
		switch (a_status) {
		case FuncStatus::Disabled:
			return "Disabled";
		case FuncStatus::Calibrating:
			return "Calibrating";
		case FuncStatus::Verified:
			return "Verified";
		case FuncStatus::AutoDisabled:
			return "AutoDisabled";
		default:
			return "Unknown";
		}
	}

	[[nodiscard]] constexpr const char* DomainToString(InvalidationDomain a_domain) noexcept
	{
		switch (a_domain) {
		case InvalidationDomain::Structural:
			return "Structural";
		case InvalidationDomain::Inventory:
			return "Inventory";
		case InvalidationDomain::Equip:
			return "Equip";
		case InvalidationDomain::Magic:
			return "Magic";
		case InvalidationDomain::Quest:
			return "Quest";
		case InvalidationDomain::List:
			return "List";
		case InvalidationDomain::Perk:
			return "Perk";
		case InvalidationDomain::Spell:
			return "Spell";
		case InvalidationDomain::Faction:
			return "Faction";
		default:
			return "Unknown";
		}
	}
}
