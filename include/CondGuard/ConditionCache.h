// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CondGuard/Types.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace condguard
{
	/// Process-wide epoch coordinator, per-function self-calibration state machine, and telemetry store.
	/// All hot-path operations are lock-free atomics.
	class ConditionEngine
	{
	public:
		explicit ConditionEngine(Config a_config = Config{});

		[[nodiscard]] const Config& GetConfig() const noexcept { return _config; }
		[[nodiscard]] bool          IsGameplayActive() const noexcept { return _gameplayActive.load(std::memory_order_acquire); }

		/// Reconfigures engine state and resets epochs and per-function status.
		void Configure(Config a_config);

		/// Gates caching to active gameplay (never during pre-dataLoaded or save loading).
		/// Always bumps all domain epochs so stale entries cannot cross load transitions.
		void SetGameplayActive(bool a_active) noexcept;

		/// Bumps the epoch for a single invalidation domain.
		void BumpDomain(InvalidationDomain a_domain) noexcept;

		/// Bumps the global epoch, invalidating all domains in a single atomic operation.
		void BumpAllDomains() noexcept;

		/// Combines global epoch (high 32 bits) and domain epoch (low 32 bits) into a collision-free stamp.
		[[nodiscard]] std::uint64_t CurrentEpoch(InvalidationDomain a_domain) const noexcept;

		/// Returns the current lifecycle status for a condition function.
		[[nodiscard]] FuncStatus GetFuncStatus(CondFuncId a_id) const noexcept;

		/// Records a bypassed query (inactive gameplay, Disabled/AutoDisabled, or zero frame stamp).
		void RecordBypass() noexcept;

		/// Classifies a cache hit as FastHit, ShadowVerifyHit, or Bypass and updates counters.
		[[nodiscard]] LookupAction ClassifyHit(CondFuncId a_id) noexcept;

		/// Returns true if the current miss should measure steady_clock latency (calibration or 1-in-16 sampling).
		[[nodiscard]] bool ShouldSampleMissLatency(CondFuncId a_id) noexcept;

		/// Records a cache miss and optionally updates the EWMA latency (pass 0 if unsampled).
		void RecordMiss(CondFuncId a_id, std::uint64_t a_elapsedNs) noexcept;

		/// Compares a cached result bitwise against vanilla ground truth and manages auto-disable.
		/// Returns true if the cached result matched vanilla exactly.
		bool RecordVerification(
			CondFuncId    a_id,
			bool          a_cachedRet,
			double        a_cachedResult,
			bool          a_vanillaRet,
			double        a_vanillaResult,
			std::uint64_t a_elapsedNs) noexcept;

		/// Returns an approximate point-in-time snapshot of aggregate and per-function telemetry.
		[[nodiscard]] AggregateStats GetStats() const noexcept;

	private:
		struct FuncState
		{
			std::atomic<std::uint8_t>  status{ static_cast<std::uint8_t>(FuncStatus::Disabled) };
			std::atomic<std::uint32_t> calibrationPasses{ 0 };
			std::atomic<std::uint64_t> calls{ 0 };
			std::atomic<std::uint64_t> fastHits{ 0 };
			std::atomic<std::uint64_t> misses{ 0 };
			std::atomic<std::uint64_t> shadowVerifications{ 0 };
			std::atomic<std::uint64_t> mismatches{ 0 };
			std::atomic<std::uint64_t> hitSampleCounter{ 0 };
			std::atomic<std::uint64_t> missSampleCounter{ 0 };
			std::atomic<std::uint64_t> avgMissLatencyNs{ 0 };
		};

		void ResetFuncStates() noexcept;
		void UpdateLatencyEwma(FuncState& a_state, std::uint64_t a_elapsedNs) noexcept;

		Config                                 _config{};
		std::atomic<bool>                      _gameplayActive{ false };
		std::atomic<std::uint32_t>             _globalEpoch{ 1 };
		std::array<std::atomic<std::uint32_t>, kDomainCount> _domainEpochs{};
		std::atomic<std::uint64_t>             _totalBypassed{ 0 };
		std::atomic<std::uint64_t>             _totalInvalidations{ 0 };
		std::array<FuncState, kFuncCount>      _funcs{};
	};

	struct LookupResult
	{
		LookupAction  action = LookupAction::Bypass;
		bool          retVal = false;
		double        result = 0.0;
		std::uint64_t preCallEpoch = 0;
		std::uint32_t effectiveFrameStamp = 0;
	};

	/// Lock-free, zero-allocation per-thread 2-way set-associative condition cache.
	/// 2048 sets x 2 ways = 4096 entries (~192 KB per active thread).
	class ThreadConditionCache
	{
	public:
		static constexpr std::size_t kNumSets = 2048;
		static constexpr std::size_t kWays = 2;

		ThreadConditionCache() noexcept = default;

		[[nodiscard]] LookupResult Lookup(
			ConditionEngine& a_engine,
			CondFuncId       a_id,
			std::uintptr_t   a_subject,
			std::uintptr_t   a_param1,
			std::uintptr_t   a_param2,
			std::uint32_t    a_frameStamp) noexcept;

		/// Stores a computed vanilla result iff preCallEpoch == postCallEpoch (no mid-call mutation).
		void Store(
			CondFuncId     a_id,
			std::uintptr_t a_subject,
			std::uintptr_t a_param1,
			std::uintptr_t a_param2,
			std::uint32_t  a_effectiveFrameStamp,
			std::uint64_t  a_preCallEpoch,
			std::uint64_t  a_postCallEpoch,
			bool           a_retVal,
			double         a_result) noexcept;

		/// Invalidates a specific cached entry (e.g. immediately after a verification mismatch).
		void InvalidateSlot(
			CondFuncId     a_id,
			std::uintptr_t a_subject,
			std::uintptr_t a_param1,
			std::uintptr_t a_param2) noexcept;

		/// Clears all slots in this thread-local cache.
		void Clear() noexcept;

	private:
		struct CacheSlot
		{
			std::uintptr_t subject = 0;
			std::uintptr_t param1 = 0;
			std::uintptr_t param2 = 0;
			std::uint64_t  combinedEpoch = 0;
			double         result = 0.0;
			std::uint32_t  frameStamp = 0;
			std::uint8_t   funcId = 0xFF;
			bool           retVal = false;
			bool           valid = false;
		};

		struct CacheSet
		{
			std::array<CacheSlot, kWays> ways{};
			std::uint8_t                 lruVictim = 0;
		};

		[[nodiscard]] static std::size_t ComputeSetIndex(
			std::uint8_t   a_funcId,
			std::uintptr_t a_subject,
			std::uintptr_t a_param1,
			std::uintptr_t a_param2) noexcept;

		std::array<CacheSet, kNumSets> _sets{};
	};
}
