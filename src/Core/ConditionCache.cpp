// SPDX-License-Identifier: GPL-3.0-or-later
#include "CondGuard/ConditionCache.h"

#include <bit>

namespace condguard
{
	namespace
	{
		[[nodiscard]] std::uint64_t Mix64(std::uint64_t a_x) noexcept
		{
			a_x += 0x9E3779B97F4A7C15ULL;
			a_x = (a_x ^ (a_x >> 30)) * 0xBF58476D1CE4E5B9ULL;
			a_x = (a_x ^ (a_x >> 27)) * 0x94D049BB133111EBULL;
			return a_x ^ (a_x >> 31);
		}
	}

	ConditionEngine::ConditionEngine(Config a_config)
	{
		for (auto& d : _domainEpochs) {
			d.store(1, std::memory_order_relaxed);
		}
		Configure(std::move(a_config));
	}

	void ConditionEngine::ResetFuncStates() noexcept
	{
		for (std::size_t i = 0; i < kFuncCount; ++i) {
			FuncStatus initial = FuncStatus::Disabled;
			if (_config.mode != OperatingMode::Disabled && _config.functionEnabled[i]) {
				initial = (_config.calibrationSamples == 0) ? FuncStatus::Verified : FuncStatus::Calibrating;
			}
			_funcs[i].status.store(static_cast<std::uint8_t>(initial), std::memory_order_release);
			_funcs[i].calibrationPasses.store(0, std::memory_order_relaxed);
			_funcs[i].calls.store(0, std::memory_order_relaxed);
			_funcs[i].fastHits.store(0, std::memory_order_relaxed);
			_funcs[i].misses.store(0, std::memory_order_relaxed);
			_funcs[i].shadowVerifications.store(0, std::memory_order_relaxed);
			_funcs[i].mismatches.store(0, std::memory_order_relaxed);
			_funcs[i].hitSampleCounter.store(0, std::memory_order_relaxed);
			_funcs[i].missSampleCounter.store(0, std::memory_order_relaxed);
			_funcs[i].avgMissLatencyNs.store(0, std::memory_order_relaxed);
		}
		_totalBypassed.store(0, std::memory_order_relaxed);
		_totalInvalidations.store(0, std::memory_order_relaxed);
	}

	void ConditionEngine::Configure(Config a_config)
	{
		_config = std::move(a_config);
		BumpAllDomains();
		ResetFuncStates();
	}

	void ConditionEngine::SetGameplayActive(bool a_active) noexcept
	{
		BumpAllDomains();
		_gameplayActive.store(a_active, std::memory_order_release);
	}

	void ConditionEngine::BumpDomain(InvalidationDomain a_domain) noexcept
	{
		const auto idx = static_cast<std::size_t>(a_domain);
		if (idx < kDomainCount) {
			_domainEpochs[idx].fetch_add(1, std::memory_order_release);
			_totalInvalidations.fetch_add(1, std::memory_order_relaxed);
		}
	}

	void ConditionEngine::BumpAllDomains() noexcept
	{
		_globalEpoch.fetch_add(1, std::memory_order_release);
		_totalInvalidations.fetch_add(1, std::memory_order_relaxed);
	}

	std::uint64_t ConditionEngine::CurrentEpoch(InvalidationDomain a_domain) const noexcept
	{
		const auto          idx = static_cast<std::size_t>(a_domain);
		const std::uint64_t global = _globalEpoch.load(std::memory_order_acquire);
		const std::uint64_t domain = (idx < kDomainCount) ? _domainEpochs[idx].load(std::memory_order_acquire) : 0ULL;
		return (global << 32) | (domain & 0xFFFFFFFFULL);
	}

	FuncStatus ConditionEngine::GetFuncStatus(CondFuncId a_id) const noexcept
	{
		const auto idx = static_cast<std::size_t>(a_id);
		if (idx >= kFuncCount) {
			return FuncStatus::Disabled;
		}
		return static_cast<FuncStatus>(_funcs[idx].status.load(std::memory_order_acquire));
	}

	void ConditionEngine::RecordBypass() noexcept
	{
		_totalBypassed.fetch_add(1, std::memory_order_relaxed);
	}

	LookupAction ConditionEngine::ClassifyHit(CondFuncId a_id) noexcept
	{
		auto&      fn = _funcs[static_cast<std::size_t>(a_id)];
		const auto status = static_cast<FuncStatus>(fn.status.load(std::memory_order_acquire));
		if (status == FuncStatus::Disabled || status == FuncStatus::AutoDisabled) {
			_totalBypassed.fetch_add(1, std::memory_order_relaxed);
			return LookupAction::Bypass;
		}

		fn.calls.fetch_add(1, std::memory_order_relaxed);

		if (_config.mode == OperatingMode::Diagnostic || status == FuncStatus::Calibrating) {
			fn.shadowVerifications.fetch_add(1, std::memory_order_relaxed);
			return LookupAction::ShadowVerifyHit;
		}

		if (_config.verifyEveryN > 0) {
			const auto seq = fn.hitSampleCounter.fetch_add(1, std::memory_order_relaxed) + 1;
			if ((seq % _config.verifyEveryN) == 0) {
				fn.shadowVerifications.fetch_add(1, std::memory_order_relaxed);
				return LookupAction::ShadowVerifyHit;
			}
		}

		fn.fastHits.fetch_add(1, std::memory_order_relaxed);
		return LookupAction::FastHit;
	}

	bool ConditionEngine::ShouldSampleMissLatency(CondFuncId a_id) noexcept
	{
		auto&      fn = _funcs[static_cast<std::size_t>(a_id)];
		const auto status = static_cast<FuncStatus>(fn.status.load(std::memory_order_acquire));
		if (status == FuncStatus::Calibrating || _config.mode == OperatingMode::Diagnostic) {
			return true;
		}
		const auto seq = fn.missSampleCounter.fetch_add(1, std::memory_order_relaxed);
		return (seq & 0xFULL) == 0ULL;
	}

	void ConditionEngine::UpdateLatencyEwma(FuncState& a_state, std::uint64_t a_elapsedNs) noexcept
	{
		if (a_elapsedNs == 0) {
			return;
		}
		std::uint64_t prev = a_state.avgMissLatencyNs.load(std::memory_order_relaxed);
		for (;;) {
			const std::uint64_t next = (prev == 0) ? a_elapsedNs : ((prev * 7ULL + a_elapsedNs) / 8ULL);
			if (a_state.avgMissLatencyNs.compare_exchange_weak(prev, next, std::memory_order_relaxed)) {
				break;
			}
		}
	}

	void ConditionEngine::RecordMiss(CondFuncId a_id, std::uint64_t a_elapsedNs) noexcept
	{
		auto& fn = _funcs[static_cast<std::size_t>(a_id)];
		fn.calls.fetch_add(1, std::memory_order_relaxed);
		fn.misses.fetch_add(1, std::memory_order_relaxed);
		UpdateLatencyEwma(fn, a_elapsedNs);
	}

	bool ConditionEngine::RecordVerification(
		CondFuncId    a_id,
		bool          a_cachedRet,
		double        a_cachedResult,
		bool          a_vanillaRet,
		double        a_vanillaResult,
		std::uint64_t a_elapsedNs) noexcept
	{
		auto&      fn = _funcs[static_cast<std::size_t>(a_id)];
		const bool matched =
			(a_cachedRet == a_vanillaRet) &&
			(std::bit_cast<std::uint64_t>(a_cachedResult) == std::bit_cast<std::uint64_t>(a_vanillaResult));

		if (matched) {
			UpdateLatencyEwma(fn, a_elapsedNs);
			const auto cur = static_cast<FuncStatus>(fn.status.load(std::memory_order_acquire));
			if (cur == FuncStatus::Calibrating) {
				const auto passes = fn.calibrationPasses.fetch_add(1, std::memory_order_relaxed) + 1;
				if (passes >= _config.calibrationSamples) {
					std::uint8_t expected = static_cast<std::uint8_t>(FuncStatus::Calibrating);
					fn.status.compare_exchange_strong(
						expected,
						static_cast<std::uint8_t>(FuncStatus::Verified),
						std::memory_order_acq_rel);
				}
			}
			return true;
		}

		// Mismatch: invalidate this function's domain immediately and disable if calibrating or threshold hit.
		const auto mismatches = fn.mismatches.fetch_add(1, std::memory_order_relaxed) + 1;
		BumpDomain(GetFuncSpec(a_id).domain);

		const auto cur = static_cast<FuncStatus>(fn.status.load(std::memory_order_acquire));
		if (cur == FuncStatus::Calibrating || mismatches >= _config.maxMismatchesPerFunction) {
			fn.status.store(static_cast<std::uint8_t>(FuncStatus::AutoDisabled), std::memory_order_release);
		}
		return false;
	}

	AggregateStats ConditionEngine::GetStats() const noexcept
	{
		AggregateStats out{};
		out.totalBypassed = _totalBypassed.load(std::memory_order_relaxed);
		out.totalInvalidations = _totalInvalidations.load(std::memory_order_relaxed);

		for (std::size_t i = 0; i < kFuncCount; ++i) {
			const auto& src = _funcs[i];
			auto&       dst = out.perFunc[i];
			dst.id = static_cast<CondFuncId>(i);
			dst.status = static_cast<FuncStatus>(src.status.load(std::memory_order_acquire));
			dst.calls = src.calls.load(std::memory_order_relaxed);
			dst.fastHits = src.fastHits.load(std::memory_order_relaxed);
			dst.misses = src.misses.load(std::memory_order_relaxed);
			dst.shadowVerifications = src.shadowVerifications.load(std::memory_order_relaxed);
			dst.mismatches = src.mismatches.load(std::memory_order_relaxed);
			dst.avgMissLatencyNs = src.avgMissLatencyNs.load(std::memory_order_relaxed);
			dst.estimatedSavedNs = dst.fastHits * dst.avgMissLatencyNs;

			out.totalCalls += dst.calls;
			out.totalFastHits += dst.fastHits;
			out.totalMisses += dst.misses;
			out.totalVerifications += dst.shadowVerifications;
			out.totalMismatches += dst.mismatches;
			out.estimatedSavedNs += dst.estimatedSavedNs;
		}
		return out;
	}

	std::size_t ThreadConditionCache::ComputeSetIndex(
		std::uint8_t   a_funcId,
		std::uintptr_t a_subject,
		std::uintptr_t a_param1,
		std::uintptr_t a_param2) noexcept
	{
		std::uint64_t h = Mix64(static_cast<std::uint64_t>(a_subject));
		h ^= Mix64(static_cast<std::uint64_t>(a_param1) + (static_cast<std::uint64_t>(a_funcId) << 56));
		h ^= Mix64(static_cast<std::uint64_t>(a_param2) ^ 0xA5A5A5A55A5A5A5AULL);
		return static_cast<std::size_t>(h & (kNumSets - 1));
	}

	LookupResult ThreadConditionCache::Lookup(
		ConditionEngine& a_engine,
		CondFuncId       a_id,
		std::uintptr_t   a_subject,
		std::uintptr_t   a_param1,
		std::uintptr_t   a_param2,
		std::uint32_t    a_frameStamp) noexcept
	{
		LookupResult res{};

		if (!a_engine.IsGameplayActive() ||
			a_engine.GetConfig().mode == OperatingMode::Disabled ||
			a_frameStamp == 0) {
			a_engine.RecordBypass();
			res.action = LookupAction::Bypass;
			return res;
		}

		const auto status = a_engine.GetFuncStatus(a_id);
		if (status == FuncStatus::Disabled || status == FuncStatus::AutoDisabled) {
			a_engine.RecordBypass();
			res.action = LookupAction::Bypass;
			return res;
		}

		const auto          funcByte = static_cast<std::uint8_t>(a_id);
		const std::uint32_t effFrame = a_engine.GetConfig().enableFrameCoherence ? a_frameStamp : 1u;
		const std::uint64_t curEpoch = a_engine.CurrentEpoch(GetFuncSpec(a_id).domain);

		res.preCallEpoch = curEpoch;
		res.effectiveFrameStamp = effFrame;

		auto& set = _sets[ComputeSetIndex(funcByte, a_subject, a_param1, a_param2)];
		for (std::size_t w = 0; w < kWays; ++w) {
			const auto& slot = set.ways[w];
			if (slot.valid &&
				slot.funcId == funcByte &&
				slot.frameStamp == effFrame &&
				slot.combinedEpoch == curEpoch &&
				slot.subject == a_subject &&
				slot.param1 == a_param1 &&
				slot.param2 == a_param2) {
				set.lruVictim = static_cast<std::uint8_t>(1u - w);
				res.action = a_engine.ClassifyHit(a_id);
				res.retVal = slot.retVal;
				res.result = slot.result;
				return res;
			}
		}

		res.action = LookupAction::Miss;
		return res;
	}

	void ThreadConditionCache::Store(
		CondFuncId     a_id,
		std::uintptr_t a_subject,
		std::uintptr_t a_param1,
		std::uintptr_t a_param2,
		std::uint32_t  a_effectiveFrameStamp,
		std::uint64_t  a_preCallEpoch,
		std::uint64_t  a_postCallEpoch,
		bool           a_retVal,
		double         a_result) noexcept
	{
		// Never cache a value computed across a domain invalidation.
		if (a_effectiveFrameStamp == 0 || a_preCallEpoch != a_postCallEpoch) {
			return;
		}

		const auto funcByte = static_cast<std::uint8_t>(a_id);
		auto&      set = _sets[ComputeSetIndex(funcByte, a_subject, a_param1, a_param2)];

		std::size_t targetWay = set.lruVictim & 1u;
		for (std::size_t w = 0; w < kWays; ++w) {
			const auto& slot = set.ways[w];
			if (!slot.valid ||
				(slot.funcId == funcByte &&
				 slot.subject == a_subject &&
				 slot.param1 == a_param1 &&
				 slot.param2 == a_param2)) {
				targetWay = w;
				break;
			}
		}

		auto& dst = set.ways[targetWay];
		dst.subject = a_subject;
		dst.param1 = a_param1;
		dst.param2 = a_param2;
		dst.combinedEpoch = a_postCallEpoch;
		dst.result = a_result;
		dst.frameStamp = a_effectiveFrameStamp;
		dst.funcId = funcByte;
		dst.retVal = a_retVal;
		dst.valid = true;

		set.lruVictim = static_cast<std::uint8_t>(1u - targetWay);
	}

	void ThreadConditionCache::InvalidateSlot(
		CondFuncId     a_id,
		std::uintptr_t a_subject,
		std::uintptr_t a_param1,
		std::uintptr_t a_param2) noexcept
	{
		const auto funcByte = static_cast<std::uint8_t>(a_id);
		auto&      set = _sets[ComputeSetIndex(funcByte, a_subject, a_param1, a_param2)];
		for (std::size_t w = 0; w < kWays; ++w) {
			auto& slot = set.ways[w];
			if (slot.valid &&
				slot.funcId == funcByte &&
				slot.subject == a_subject &&
				slot.param1 == a_param1 &&
				slot.param2 == a_param2) {
				slot.valid = false;
				set.lruVictim = static_cast<std::uint8_t>(w);
			}
		}
	}

	void ThreadConditionCache::Clear() noexcept
	{
		for (auto& set : _sets) {
			for (auto& slot : set.ways) {
				slot.valid = false;
			}
			set.lruVictim = 0;
		}
	}
}
