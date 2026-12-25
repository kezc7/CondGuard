// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CondGuard/ConditionCache.h"
#include "CondGuard/Types.h"

namespace condguard::hooks
{
	/// Returns the process-wide ConditionEngine coordinator.
	[[nodiscard]] ConditionEngine& GetEngine() noexcept;

	/// Configures the engine, swaps SCRIPT_FUNCTION::conditionFunction pointers, and hooks
	/// BGSListForm mutator vtable slots once. Zero trampoline bytes used.
	void Install(const Config& a_config);

	/// Logs an aggregate and per-function telemetry summary to CondGuard.log.
	/// Must NEVER be called inside condition hooks.
	void LogTelemetry(const char* a_reason);
}
