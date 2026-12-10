// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		/** See UnloadingModule::RestoreFodderPackageLedgerRecord. */
		[[nodiscard]] static bool RestoreFodderPackageLedgerRecord(const FName FodderPackageName)
		{
			return UnloadingModule::RestoreFodderPackageLedgerRecord(FodderPackageName);
		}
	};
} // namespace UE::Mass::Test
