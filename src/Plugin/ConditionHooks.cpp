// SPDX-License-Identifier: GPL-3.0-or-later
#include "Plugin/ConditionHooks.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace condguard::hooks
{
	namespace
	{
		ConditionEngine g_engine{};
		std::once_flag  g_installOnce;

		thread_local std::unique_ptr<ThreadConditionCache> t_cache;
		thread_local std::uint32_t                         t_depth = 0;

		struct DepthGuard
		{
			std::uint32_t& depth;
			bool           outermost;

			explicit DepthGuard(std::uint32_t& a_depth) noexcept :
				depth(a_depth),
				outermost(a_depth == 0)
			{
				++depth;
			}

			~DepthGuard() noexcept { --depth; }
		};

		[[nodiscard]] std::uint64_t NowSteadyNs() noexcept
		{
			return static_cast<std::uint64_t>(
				std::chrono::duration_cast<std::chrono::nanoseconds>(
					std::chrono::steady_clock::now().time_since_epoch())
					.count());
		}

		[[nodiscard]] std::uint32_t ReadFrameStamp() noexcept
		{
			auto* ui = RE::UI::GetSingleton();
			return ui ? ui->uiTimer.lastPerformanceCount : 0u;
		}

		[[nodiscard]] ThreadConditionCache& GetThreadCache()
		{
			if (!t_cache) {
				t_cache = std::make_unique<ThreadConditionCache>();
			}
			return *t_cache;
		}

		template <CondFuncId Id>
		struct ConditionThunk
		{
			static bool thunk(
				RE::TESObjectREFR* a_thisObj,
				void*              a_param1,
				void*              a_param2,
				double&            a_result)
			{
				DepthGuard guard(t_depth);
				if (!guard.outermost || !g_engine.IsGameplayActive()) {
					return _original(a_thisObj, a_param1, a_param2, a_result);
				}

				const auto frameStamp = ReadFrameStamp();
				if (frameStamp == 0u) {
					g_engine.RecordBypass();
					return _original(a_thisObj, a_param1, a_param2, a_result);
				}

				const auto subj = reinterpret_cast<std::uintptr_t>(a_thisObj);
				const auto p1 = reinterpret_cast<std::uintptr_t>(a_param1);
				const auto p2 = reinterpret_cast<std::uintptr_t>(a_param2);

				auto&      cache = GetThreadCache();
				const auto lookup = cache.Lookup(g_engine, Id, subj, p1, p2, frameStamp);

				if (lookup.action == LookupAction::FastHit) {
					a_result = lookup.result;
					return lookup.retVal;
				}

				if (lookup.action == LookupAction::ShadowVerifyHit) {
					const auto t0 = NowSteadyNs();
					const bool origRet = _original(a_thisObj, a_param1, a_param2, a_result);
					const auto elapsed = NowSteadyNs() - t0;

					const bool matched = g_engine.RecordVerification(
						Id,
						lookup.retVal,
						lookup.result,
						origRet,
						a_result,
						elapsed);
					if (!matched) {
						cache.InvalidateSlot(Id, subj, p1, p2);
					}
					return origRet;
				}

				if (lookup.action == LookupAction::Miss) {
					const bool    sample = g_engine.ShouldSampleMissLatency(Id);
					const auto    t0 = sample ? NowSteadyNs() : 0ULL;
					const bool    origRet = _original(a_thisObj, a_param1, a_param2, a_result);
					const auto    elapsed = sample ? (NowSteadyNs() - t0) : 0ULL;
					const auto    postEpoch = g_engine.CurrentEpoch(GetFuncSpec(Id).domain);

					cache.Store(
						Id,
						subj,
						p1,
						p2,
						lookup.effectiveFrameStamp,
						lookup.preCallEpoch,
						postEpoch,
						origRet,
						a_result);
					g_engine.RecordMiss(Id, elapsed);
					return origRet;
				}

				return _original(a_thisObj, a_param1, a_param2, a_result);
			}

			static inline RE::SCRIPT_FUNCTION::Condition_t* _original = nullptr;
		};

		template <CondFuncId Id>
		bool InstallOne(const Config& a_config)
		{
			const auto idx = static_cast<std::size_t>(Id);
			const auto& spec = kCondFuncSpecs[idx];
			if (!a_config.functionEnabled[idx]) {
				logger::info("  [skip] {} (disabled in config)", spec.name);
				return false;
			}

			auto* cmd = RE::SCRIPT_FUNCTION::LocateScriptCommand(spec.name);
			if (!cmd || !cmd->conditionFunction) {
				logger::warn("  [miss] {} not found or has no conditionFunction", spec.name);
				return false;
			}

			ConditionThunk<Id>::_original = cmd->conditionFunction;
			const auto targetAddr = reinterpret_cast<std::uintptr_t>(&cmd->conditionFunction);
			const auto newFnAddr = reinterpret_cast<std::uintptr_t>(&ConditionThunk<Id>::thunk);
			REL::safe_write(targetAddr, newFnAddr);

			logger::info(
				"  [hook] {} (domain={}, expectedOpcode={})",
				spec.name,
				DomainToString(spec.domain),
				spec.expectedOpcodeIdx);
			return true;
		}

		// BGSListForm mutator hooks (vtable[0] slots 0x05, 0x0F, 0x12) — zero trampoline bytes.
		struct BGSListFormClearDataHook
		{
			static void thunk(RE::BGSListForm* a_this)
			{
				func(a_this);
				g_engine.BumpDomain(InvalidationDomain::List);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct BGSListFormLoadGameHook
		{
			static void thunk(RE::BGSListForm* a_this, RE::BGSLoadFormBuffer* a_buf)
			{
				func(a_this, a_buf);
				g_engine.BumpDomain(InvalidationDomain::List);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct BGSListFormRevertHook
		{
			static void thunk(RE::BGSListForm* a_this, RE::BGSLoadFormBuffer* a_buf)
			{
				func(a_this, a_buf);
				g_engine.BumpDomain(InvalidationDomain::List);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	ConditionEngine& GetEngine() noexcept
	{
		return g_engine;
	}

	void Install(const Config& a_config)
	{
		std::call_once(g_installOnce, [&]() {
			g_engine.Configure(a_config);

			if (a_config.mode == OperatingMode::Disabled) {
				logger::info("Mode is Disabled; no condition or FormList hooks installed.");
				return;
			}

			logger::info("Installing zero-trampoline SCRIPT_FUNCTION condition hooks...");
			std::uint32_t hookedCount = 0;

			hookedCount += InstallOne<CondFuncId::GetItemCount>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::IsInList>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::HasKeyword>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::WornHasKeyword>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::WornApparelHasKeywordCount>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::GetEquipped>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::HasPerk>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::HasMagicEffect>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::HasMagicEffectKeyword>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::HasSpell>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::GetInFaction>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::GetFactionRank>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::GetStage>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::GetStageDone>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::GetQuestRunning>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::GetIsRace>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::GetIsSex>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::GetIsID>(a_config) ? 1u : 0u;
			hookedCount += InstallOne<CondFuncId::GetIsClass>(a_config) ? 1u : 0u;

			REL::Relocation<std::uintptr_t> listVtbl{ RE::VTABLE_BGSListForm[0] };
			BGSListFormClearDataHook::func = listVtbl.write_vfunc(0x05, BGSListFormClearDataHook::thunk);
			BGSListFormLoadGameHook::func = listVtbl.write_vfunc(0x0F, BGSListFormLoadGameHook::thunk);
			BGSListFormRevertHook::func = listVtbl.write_vfunc(0x12, BGSListFormRevertHook::thunk);

			logger::info(
				"Installed {}/{} condition hooks + 3 BGSListForm vtable hooks (0 trampoline bytes). mode={}, calibrationSamples={}, verifyEveryN={}, maxMismatchesPerFunction={}, frameCoherence={}",
				hookedCount,
				kFuncCount,
				OperatingModeToString(a_config.mode),
				a_config.calibrationSamples,
				a_config.verifyEveryN,
				a_config.maxMismatchesPerFunction,
				a_config.enableFrameCoherence);
		});
	}

	void LogTelemetry(const char* a_reason)
	{
		const auto s = g_engine.GetStats();
		const auto hitPct = (s.totalCalls > 0) ? (100.0 * static_cast<double>(s.totalFastHits) / static_cast<double>(s.totalCalls)) : 0.0;
		const auto savedMs = static_cast<double>(s.estimatedSavedNs) / 1'000'000.0;

		logger::info(
			"[{}] calls={} fastHits={} ({:.1f}%) misses={} bypassed={} verify={} mismatches={} invalidations={} estSaved={:.2f}ms",
			a_reason ? a_reason : "Telemetry",
			s.totalCalls,
			s.totalFastHits,
			hitPct,
			s.totalMisses,
			s.totalBypassed,
			s.totalVerifications,
			s.totalMismatches,
			s.totalInvalidations,
			savedMs);

		std::vector<PerFuncStats> activeFuncs;
		activeFuncs.reserve(kFuncCount);
		for (const auto& fn : s.perFunc) {
			if (fn.calls > 0 || fn.mismatches > 0 || fn.status == FuncStatus::AutoDisabled) {
				activeFuncs.push_back(fn);
			}
		}

		std::sort(activeFuncs.begin(), activeFuncs.end(), [](const PerFuncStats& a_a, const PerFuncStats& a_b) {
			if (a_a.estimatedSavedNs != a_b.estimatedSavedNs) {
				return a_a.estimatedSavedNs > a_b.estimatedSavedNs;
			}
			return a_a.calls > a_b.calls;
		});

		for (const auto& fn : activeFuncs) {
			const auto& spec = GetFuncSpec(fn.id);
			const auto  fnPct = (fn.calls > 0) ? (100.0 * static_cast<double>(fn.fastHits) / static_cast<double>(fn.calls)) : 0.0;
			const auto  avgUs = static_cast<double>(fn.avgMissLatencyNs) / 1'000.0;
			const auto  fnSavedMs = static_cast<double>(fn.estimatedSavedNs) / 1'000'000.0;
			logger::info(
				"  - {:26s} [{}] calls={} hits={} ({:.1f}%) avgMiss={:.2f}us saved={:.2f}ms mismatches={}",
				spec.name,
				FuncStatusToString(fn.status),
				fn.calls,
				fn.fastHits,
				fnPct,
				avgUs,
				fnSavedMs,
				fn.mismatches);
		}
	}
}
