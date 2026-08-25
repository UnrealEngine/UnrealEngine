// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace EditorToolsetLayoutTest
{
	/** Flags for the vendored layout specs. Replaces the upstream test fixture header,
	 *  which reached into the DSL parser and formatter for helpers these specs never call.
	 */
	inline constexpr EAutomationTestFlags Flags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter |
		EAutomationTestFlags::CriticalPriority;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
