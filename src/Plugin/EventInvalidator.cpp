// SPDX-License-Identifier: GPL-3.0-or-later
#include "Plugin/EventInvalidator.h"
#include "Plugin/ConditionHooks.h"

#include <mutex>

namespace condguard::events
{
	namespace
	{
		std::once_flag g_registerOnce;

		class InvalidatorSink final :
			public RE::BSTEventSink<RE::TESContainerChangedEvent>,
			public RE::BSTEventSink<RE::TESEquipEvent>,
			public RE::BSTEventSink<RE::TESActiveEffectApplyRemoveEvent>,
			public RE::BSTEventSink<RE::TESMagicEffectApplyEvent>,
			public RE::BSTEventSink<RE::TESQuestStageEvent>,
			public RE::BSTEventSink<RE::TESQuestStartStopEvent>,
			public RE::BSTEventSink<RE::TESQuestInitEvent>,
			public RE::BSTEventSink<RE::TESBookReadEvent>,
			public RE::BSTEventSink<RE::TESCombatEvent>,
			public RE::BSTEventSink<RE::TESDeathEvent>,
			public RE::BSTEventSink<RE::TESResetEvent>,
			public RE::BSTEventSink<RE::TESFormDeleteEvent>,
			public RE::BSTEventSink<RE::TESSwitchRaceCompleteEvent>,
			public RE::BSTEventSink<RE::TESCellAttachDetachEvent>,
			public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
			public RE::BSTEventSink<RE::MenuModeChangeEvent>
		{
		public:
			static InvalidatorSink* GetSingleton()
			{
				static InvalidatorSink instance;
				return &instance;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESContainerChangedEvent*,
				RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
			{
				auto& eng = hooks::GetEngine();
				eng.BumpDomain(InvalidationDomain::Inventory);
				eng.BumpDomain(InvalidationDomain::Equip);
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESEquipEvent*,
				RE::BSTEventSource<RE::TESEquipEvent>*) override
			{
				hooks::GetEngine().BumpDomain(InvalidationDomain::Equip);
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESActiveEffectApplyRemoveEvent*,
				RE::BSTEventSource<RE::TESActiveEffectApplyRemoveEvent>*) override
			{
				hooks::GetEngine().BumpDomain(InvalidationDomain::Magic);
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESMagicEffectApplyEvent*,
				RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
			{
				hooks::GetEngine().BumpDomain(InvalidationDomain::Magic);
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESQuestStageEvent*,
				RE::BSTEventSource<RE::TESQuestStageEvent>*) override
			{
				auto& eng = hooks::GetEngine();
				eng.BumpDomain(InvalidationDomain::Quest);
				eng.BumpDomain(InvalidationDomain::Perk);
				eng.BumpDomain(InvalidationDomain::Spell);
				eng.BumpDomain(InvalidationDomain::Faction);
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESQuestStartStopEvent*,
				RE::BSTEventSource<RE::TESQuestStartStopEvent>*) override
			{
				hooks::GetEngine().BumpDomain(InvalidationDomain::Quest);
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESQuestInitEvent*,
				RE::BSTEventSource<RE::TESQuestInitEvent>*) override
			{
				hooks::GetEngine().BumpDomain(InvalidationDomain::Quest);
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESBookReadEvent*,
				RE::BSTEventSource<RE::TESBookReadEvent>*) override
			{
				auto& eng = hooks::GetEngine();
				eng.BumpDomain(InvalidationDomain::Spell);
				eng.BumpDomain(InvalidationDomain::Perk);
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESCombatEvent*,
				RE::BSTEventSource<RE::TESCombatEvent>*) override
			{
				hooks::GetEngine().BumpDomain(InvalidationDomain::Faction);
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESDeathEvent*,
				RE::BSTEventSource<RE::TESDeathEvent>*) override
			{
				hooks::GetEngine().BumpAllDomains();
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESResetEvent*,
				RE::BSTEventSource<RE::TESResetEvent>*) override
			{
				hooks::GetEngine().BumpAllDomains();
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESFormDeleteEvent*,
				RE::BSTEventSource<RE::TESFormDeleteEvent>*) override
			{
				hooks::GetEngine().BumpAllDomains();
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESSwitchRaceCompleteEvent*,
				RE::BSTEventSource<RE::TESSwitchRaceCompleteEvent>*) override
			{
				hooks::GetEngine().BumpAllDomains();
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESCellAttachDetachEvent*,
				RE::BSTEventSource<RE::TESCellAttachDetachEvent>*) override
			{
				hooks::GetEngine().BumpDomain(InvalidationDomain::Structural);
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::MenuOpenCloseEvent*,
				RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				hooks::GetEngine().BumpAllDomains();
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(
				const RE::MenuModeChangeEvent*,
				RE::BSTEventSource<RE::MenuModeChangeEvent>*) override
			{
				hooks::GetEngine().BumpAllDomains();
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void Register()
	{
		std::call_once(g_registerOnce, []() {
			auto* sink = InvalidatorSink::GetSingleton();

			if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
				holder->AddEventSink<RE::TESContainerChangedEvent>(sink);
				holder->AddEventSink<RE::TESEquipEvent>(sink);
				holder->AddEventSink<RE::TESActiveEffectApplyRemoveEvent>(sink);
				holder->AddEventSink<RE::TESMagicEffectApplyEvent>(sink);
				holder->AddEventSink<RE::TESQuestStageEvent>(sink);
				holder->AddEventSink<RE::TESQuestStartStopEvent>(sink);
				holder->AddEventSink<RE::TESQuestInitEvent>(sink);
				holder->AddEventSink<RE::TESBookReadEvent>(sink);
				holder->AddEventSink<RE::TESCombatEvent>(sink);
				holder->AddEventSink<RE::TESDeathEvent>(sink);
				holder->AddEventSink<RE::TESResetEvent>(sink);
				holder->AddEventSink<RE::TESFormDeleteEvent>(sink);
				holder->AddEventSink<RE::TESSwitchRaceCompleteEvent>(sink);
				holder->AddEventSink<RE::TESCellAttachDetachEvent>(sink);
				logger::info("Registered 14 ScriptEventSourceHolder invalidation sinks.");
			} else {
				logger::warn("ScriptEventSourceHolder unavailable; event invalidation incomplete.");
			}

			if (auto* ui = RE::UI::GetSingleton()) {
				ui->AddEventSink<RE::MenuOpenCloseEvent>(sink);
				ui->AddEventSink<RE::MenuModeChangeEvent>(sink);
				logger::info("Registered 2 UI menu invalidation sinks.");
			} else {
				logger::warn("UI singleton unavailable; menu invalidation sinks not registered.");
			}
		});
	}
}
