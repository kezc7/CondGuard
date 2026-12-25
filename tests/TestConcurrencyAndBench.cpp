// SPDX-License-Identifier: GPL-3.0-or-later
#include <catch2/catch_test_macros.hpp>

#include "CondGuard/ConditionCache.h"

#include <atomic>
#include <chrono>
#include <iostream>
#include <numeric>
#include <thread>
#include <vector>

using namespace condguard;

TEST_CASE("ConditionEngine and ThreadConditionCache withstand heavy concurrent access and invalidations", "[Concurrency]")
{
	Config cfg{};
	cfg.calibrationSamples = 8;
	cfg.verifyEveryN = 32;
	cfg.maxMismatchesPerFunction = 100;

	ConditionEngine engine(cfg);
	engine.SetGameplayActive(true);

	std::atomic<bool> stopInvalidator{ false };
	std::thread       invalidator([&]() {
		std::uint32_t tick = 0;
		while (!stopInvalidator.load(std::memory_order_relaxed)) {
			const auto dom = static_cast<InvalidationDomain>(tick % kDomainCount);
			engine.BumpDomain(dom);
			if ((tick % 64) == 0) {
				engine.BumpAllDomains();
			}
			++tick;
			std::this_thread::yield();
		}
	});

	constexpr int               kThreads = 8;
	constexpr int               kIters = 15000;
	std::atomic<std::uint64_t>  failures{ 0 };
	std::vector<std::thread>    workers;
	workers.reserve(kThreads);

	for (int t = 0; t < kThreads; ++t) {
		workers.emplace_back([&, t]() {
			ThreadConditionCache cache;
			for (int i = 0; i < kIters; ++i) {
				const auto           id = static_cast<CondFuncId>((t + i) % kFuncCount);
				const std::uintptr_t subj = 0x10000 + (t * 4);
				const std::uintptr_t p1 = 0x20000 + (i % 8);
				const std::uint32_t  frame = static_cast<std::uint32_t>(1 + (i / 64));

				const auto expectedRet = ((p1 & 1u) == 0u);
				const auto expectedVal = expectedRet ? 1.0 : 0.0;

				const auto r = cache.Lookup(engine, id, subj, p1, 0, frame);
				if (r.action == LookupAction::Miss) {
					const auto post = engine.CurrentEpoch(GetFuncSpec(id).domain);
					cache.Store(id, subj, p1, 0, r.effectiveFrameStamp, r.preCallEpoch, post, expectedRet, expectedVal);
					engine.RecordMiss(id, 400);
				} else if (r.action == LookupAction::ShadowVerifyHit) {
					if (!engine.RecordVerification(id, r.retVal, r.result, expectedRet, expectedVal, 400)) {
						failures.fetch_add(1, std::memory_order_relaxed);
					}
				} else if (r.action == LookupAction::FastHit) {
					if (r.retVal != expectedRet || r.result != expectedVal) {
						failures.fetch_add(1, std::memory_order_relaxed);
					}
				}
			}
		});
	}

	for (auto& w : workers) {
		w.join();
	}
	stopInvalidator.store(true, std::memory_order_relaxed);
	invalidator.join();

	const auto stats = engine.GetStats();
	CHECK(failures.load() == 0);
	CHECK(stats.totalCalls == kThreads * kIters);
	CHECK(stats.totalMismatches == 0);
}

TEST_CASE("Benchmark: CondGuard FastHit vs simulated O(N=500) FormList/inventory scan", "[Benchmark]")
{
	std::vector<std::uintptr_t> formList(500);
	std::iota(formList.begin(), formList.end(), std::uintptr_t{ 0x100000 });
	const std::uintptr_t targetForm = 0x100000 + 499; // worst-case tail scan

	Config cfg{};
	cfg.calibrationSamples = 0;
	cfg.verifyEveryN = 0;
	ConditionEngine      engine(cfg);
	ThreadConditionCache cache;
	engine.SetGameplayActive(true);

	constexpr std::uintptr_t kSubj = 0x14;
	constexpr std::uint32_t  kFrame = 777;

	auto warm = cache.Lookup(engine, CondFuncId::IsInList, kSubj, targetForm, 0xABCD, kFrame);
	REQUIRE(warm.action == LookupAction::Miss);
	cache.Store(CondFuncId::IsInList, kSubj, targetForm, 0xABCD, warm.effectiveFrameStamp, warm.preCallEpoch, warm.preCallEpoch, true, 1.0);

	constexpr int kSamples = 200000;

	const auto t0 = std::chrono::steady_clock::now();
	volatile std::uint64_t sinkScan = 0;
	for (int i = 0; i < kSamples; ++i) {
		bool found = false;
		for (const auto item : formList) {
			if (item == targetForm) {
				found = true;
				break;
			}
		}
		sinkScan = sinkScan + (found ? 1u : 0u);
	}
	const auto t1 = std::chrono::steady_clock::now();

	const auto t2 = std::chrono::steady_clock::now();
	volatile std::uint64_t sinkCg = 0;
	for (int i = 0; i < kSamples; ++i) {
		const auto r = cache.Lookup(engine, CondFuncId::IsInList, kSubj, targetForm, 0xABCD, kFrame);
		sinkCg = sinkCg + (r.action == LookupAction::FastHit && r.retVal ? 1u : 0u);
	}
	const auto t3 = std::chrono::steady_clock::now();

	const double scanNs = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) / kSamples;
	const double cgNs = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t3 - t2).count()) / kSamples;
	const double speedup = (cgNs > 0.0) ? (scanNs / cgNs) : 0.0;

	std::cout << "[CondGuard Benchmark] Simulated O(500) list scan: " << scanNs
	          << " ns/op | CondGuard FastHit: " << cgNs
	          << " ns/op | Speedup: " << speedup << "x\n";

	CHECK(sinkScan == kSamples);
	CHECK(sinkCg == kSamples);
	CHECK(cgNs < scanNs);
}
