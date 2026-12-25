// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch_test_macros.hpp>

#include "CondGuard/ConditionCache.h"

#include <cmath>
#include <limits>

using namespace condguard;

TEST_CASE("ConditionEngine calibrates, serves FastHit, and computes saved telemetry", "[ConditionCache]")
{
	Config cfg{};
	cfg.calibrationSamples = 3;
	cfg.verifyEveryN = 0;

	ConditionEngine      engine(cfg);
	ThreadConditionCache cache;
	engine.SetGameplayActive(true);

	constexpr std::uintptr_t kSubj = 0x1001;
	constexpr std::uintptr_t kItem = 0x2002;
	constexpr std::uint32_t  kFrame = 100;

	// First lookup -> Miss
	auto r = cache.Lookup(engine, CondFuncId::GetItemCount, kSubj, kItem, 0, kFrame);
	REQUIRE(r.action == LookupAction::Miss);
	cache.Store(CondFuncId::GetItemCount, kSubj, kItem, 0, r.effectiveFrameStamp, r.preCallEpoch, engine.CurrentEpoch(InvalidationDomain::Inventory), true, 12.0);
	engine.RecordMiss(CondFuncId::GetItemCount, 2000);

	// Next 3 hits shadow-verify during calibration.
	for (int i = 0; i < 3; ++i) {
		r = cache.Lookup(engine, CondFuncId::GetItemCount, kSubj, kItem, 0, kFrame);
		REQUIRE(r.action == LookupAction::ShadowVerifyHit);
		CHECK(r.retVal == true);
		CHECK(r.result == 12.0);
		CHECK(engine.RecordVerification(CondFuncId::GetItemCount, r.retVal, r.result, true, 12.0, 2000));
	}

	// Now promoted to Verified -> FastHit!
	CHECK(engine.GetFuncStatus(CondFuncId::GetItemCount) == FuncStatus::Verified);
	r = cache.Lookup(engine, CondFuncId::GetItemCount, kSubj, kItem, 0, kFrame);
	CHECK(r.action == LookupAction::FastHit);
	CHECK(r.retVal == true);
	CHECK(r.result == 12.0);

	const auto stats = engine.GetStats();
	const auto& fn = stats.perFunc[static_cast<std::size_t>(CondFuncId::GetItemCount)];
	CHECK(fn.misses == 1);
	CHECK(fn.shadowVerifications == 3);
	CHECK(fn.fastHits == 1);
	CHECK(fn.estimatedSavedNs == 2000);
	CHECK(stats.totalMismatches == 0);
}

TEST_CASE("Calibration mismatch auto-disables only the offending function", "[ConditionCache]")
{
	Config cfg{};
	cfg.calibrationSamples = 4;
	cfg.verifyEveryN = 0;

	ConditionEngine      engine(cfg);
	ThreadConditionCache cache;
	engine.SetGameplayActive(true);

	auto r1 = cache.Lookup(engine, CondFuncId::GetItemCount, 0x1, 0x2, 0, 10);
	cache.Store(CondFuncId::GetItemCount, 0x1, 0x2, 0, r1.effectiveFrameStamp, r1.preCallEpoch, r1.preCallEpoch, true, 5.0);

	auto r2 = cache.Lookup(engine, CondFuncId::HasPerk, 0x1, 0x3, 0, 10);
	cache.Store(CondFuncId::HasPerk, 0x1, 0x3, 0, r2.effectiveFrameStamp, r2.preCallEpoch, r2.preCallEpoch, true, 1.0);

	// Mismatch on GetItemCount during calibration disables GetItemCount only.
	CHECK_FALSE(engine.RecordVerification(CondFuncId::GetItemCount, true, 5.0, true, 6.0, 1000));
	CHECK(engine.GetFuncStatus(CondFuncId::GetItemCount) == FuncStatus::AutoDisabled);
	CHECK(cache.Lookup(engine, CondFuncId::GetItemCount, 0x1, 0x2, 0, 10).action == LookupAction::Bypass);

	// HasPerk remains calibrating and operational.
	CHECK(engine.GetFuncStatus(CondFuncId::HasPerk) == FuncStatus::Calibrating);
	CHECK(cache.Lookup(engine, CondFuncId::HasPerk, 0x1, 0x3, 0, 10).action == LookupAction::ShadowVerifyHit);
}

TEST_CASE("Post-calibration spot check auto-disables after mismatch threshold and checks bitwise doubles", "[ConditionCache]")
{
	Config cfg{};
	cfg.calibrationSamples = 0;
	cfg.verifyEveryN = 2;
	cfg.maxMismatchesPerFunction = 2;

	ConditionEngine      engine(cfg);
	ThreadConditionCache cache;
	engine.SetGameplayActive(true);

	// Bitwise -0.0 vs +0.0 MUST be treated as a mismatch.
	const double posZero = +0.0;
	const double negZero = -0.0;
	CHECK_FALSE(engine.RecordVerification(CondFuncId::GetStage, true, posZero, true, negZero, 500));
	CHECK(engine.GetFuncStatus(CondFuncId::GetStage) == FuncStatus::Verified);

	// Second mismatch (NaN mismatch) reaches threshold -> AutoDisabled.
	const double qNaN = std::numeric_limits<double>::quiet_NaN();
	CHECK_FALSE(engine.RecordVerification(CondFuncId::GetStage, true, qNaN, true, 0.0, 500));
	CHECK(engine.GetFuncStatus(CondFuncId::GetStage) == FuncStatus::AutoDisabled);
}

TEST_CASE("Domain invalidation is isolated and frame rollover / inactive / mid-call mutation fail safe", "[ConditionCache]")
{
	Config cfg{};
	cfg.calibrationSamples = 0;
	cfg.verifyEveryN = 0;

	ConditionEngine      engine(cfg);
	ThreadConditionCache cache;

	// Gameplay inactive -> Bypass.
	CHECK(cache.Lookup(engine, CondFuncId::HasPerk, 0x1, 0x2, 0, 10).action == LookupAction::Bypass);

	engine.SetGameplayActive(true);

	// Zero frame stamp -> Bypass.
	CHECK(cache.Lookup(engine, CondFuncId::HasPerk, 0x1, 0x2, 0, 0).action == LookupAction::Bypass);

	// Populate GetItemCount (Inventory) and HasPerk (Perk) in frame 10.
	auto inv = cache.Lookup(engine, CondFuncId::GetItemCount, 0x1, 0xA, 0, 10);
	cache.Store(CondFuncId::GetItemCount, 0x1, 0xA, 0, inv.effectiveFrameStamp, inv.preCallEpoch, inv.preCallEpoch, true, 3.0);

	auto perk = cache.Lookup(engine, CondFuncId::HasPerk, 0x1, 0xB, 0, 10);
	cache.Store(CondFuncId::HasPerk, 0x1, 0xB, 0, perk.effectiveFrameStamp, perk.preCallEpoch, perk.preCallEpoch, true, 1.0);

	// Bumping Inventory invalidates GetItemCount ONLY.
	engine.BumpDomain(InvalidationDomain::Inventory);
	CHECK(cache.Lookup(engine, CondFuncId::GetItemCount, 0x1, 0xA, 0, 10).action == LookupAction::Miss);
	CHECK(cache.Lookup(engine, CondFuncId::HasPerk, 0x1, 0xB, 0, 10).action == LookupAction::FastHit);

	// BumpAllDomains invalidates HasPerk too.
	engine.BumpAllDomains();
	CHECK(cache.Lookup(engine, CondFuncId::HasPerk, 0x1, 0xB, 0, 10).action == LookupAction::Miss);

	// Store with mismatched pre/post epoch MUST be discarded.
	const auto pre = engine.CurrentEpoch(InvalidationDomain::List);
	engine.BumpDomain(InvalidationDomain::List);
	const auto post = engine.CurrentEpoch(InvalidationDomain::List);
	cache.Store(CondFuncId::IsInList, 0x1, 0xC, 0, 10, pre, post, true, 1.0);
	CHECK(cache.Lookup(engine, CondFuncId::IsInList, 0x1, 0xC, 0, 10).action == LookupAction::Miss);

	// Frame rollover invalidates entries automatically.
	auto f10 = cache.Lookup(engine, CondFuncId::HasKeyword, 0x1, 0xD, 0, 10);
	cache.Store(CondFuncId::HasKeyword, 0x1, 0xD, 0, f10.effectiveFrameStamp, f10.preCallEpoch, f10.preCallEpoch, true, 1.0);
	CHECK(cache.Lookup(engine, CondFuncId::HasKeyword, 0x1, 0xD, 0, 10).action == LookupAction::FastHit);
	CHECK(cache.Lookup(engine, CondFuncId::HasKeyword, 0x1, 0xD, 0, 11).action == LookupAction::Miss);
}

TEST_CASE("Diagnostic and Disabled modes obey strict safety semantics", "[ConditionCache]")
{
	ThreadConditionCache cache;

	Config diagCfg{};
	diagCfg.mode = OperatingMode::Diagnostic;
	diagCfg.calibrationSamples = 0;
	ConditionEngine diagEngine(diagCfg);
	diagEngine.SetGameplayActive(true);

	auto r = cache.Lookup(diagEngine, CondFuncId::IsInList, 0x1, 0x2, 0, 5);
	cache.Store(CondFuncId::IsInList, 0x1, 0x2, 0, r.effectiveFrameStamp, r.preCallEpoch, r.preCallEpoch, true, 1.0);
	CHECK(cache.Lookup(diagEngine, CondFuncId::IsInList, 0x1, 0x2, 0, 5).action == LookupAction::ShadowVerifyHit);
	CHECK(diagEngine.GetStats().totalFastHits == 0);

	Config offCfg{};
	offCfg.mode = OperatingMode::Disabled;
	ConditionEngine offEngine(offCfg);
	offEngine.SetGameplayActive(true);
	CHECK(cache.Lookup(offEngine, CondFuncId::IsInList, 0x1, 0x2, 0, 5).action == LookupAction::Bypass);
}
