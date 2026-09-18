// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AITestsCommon.h"
#include "Mass/ModuleElementLedger.h"
#include "MassUnloadingTestUtils.h"
#include "Misc/AutomationTest.h"

namespace UE::Mass::Test
{
	/** Shared surface for tests that simulate unloads of the fodder package on the live ledger. */
	struct FFodderSweepTestBase : FAITestBase
	{
		/**
		 * Restores the fodder package's ledger record, which every sweep drops for the packages it swept.
		 * @return whether the package is Mass-relevant afterwards.
		 * A seen package with no record is skipped as Mass-free without running a single participant or emitting any
		 * diagnostic, so callers assert on this instead of trusting the sweep call that follows.
		 */
		[[nodiscard]] static bool EnsureFodderPackageIsMassRelevant(const FName FodderPackageName)
		{
			if (ModuleElementLedger::IsPackageMassRelevant(FodderPackageName) == false)
			{
				UnloadingModule::BroadcastRegisteredFor(UnloadingModule::ModuleName);
			}
			return ModuleElementLedger::IsPackageMassRelevant(FodderPackageName);
		}

		/**
		 * Suppresses the sparse-element gap report an InstanceData-stage purge will make once a participant of that
		 * stage exists - EModuleUnloadStage::InstanceData documents that none does yet.
		 * Suppressed rather than counted: how many live entity managers report depends on the host.
		 */
		void SuppressSparseElementGapReport()
		{
			GetTestRunner().AddExpectedMessagePlain(TEXT("entities holding the dying types purely as sparse elements are not purged")
				, EAutomationExpectedMessageFlags::Contains, -1);
		}
	};
} // namespace UE::Mass::Test
