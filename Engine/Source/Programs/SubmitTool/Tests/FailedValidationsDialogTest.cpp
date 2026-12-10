// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "View/Widgets/FailedValidationsDialog.h"

GROUP_TEST_CASE("FailedValidationsDialogTest", "SubmitTool::View::FailedValidationsDialog::NextCyclesToUnresolvedTabs", "[SubmitTool][View][FailedValidationsDialog]")
{
	// Tabs 1 and 3 unresolved; focus on tab 3.
	const TArray<bool> Resolved = { true, false, true, false };

	CHECK_EQUALS(TEXT("Next wraps around to the first unresolved tab"), FFailedValidationsNavigation::FindNextUnresolved(Resolved, 3), 1);
	CHECK_EQUALS(TEXT("Next skips resolved tabs"), FFailedValidationsNavigation::FindNextUnresolved(Resolved, 1), 3);
	CHECK_EQUALS(TEXT("Another tab is unresolved, so the button is Next"), FFailedValidationsNavigation::IsSubmitStep(Resolved, 1), false);
}

GROUP_TEST_CASE("FailedValidationsDialogTest", "SubmitTool::View::FailedValidationsDialog::SubmitNeedsTheFocusedTabResolved", "[SubmitTool][View][FailedValidationsDialog]")
{
	// Only the focused tab is unresolved.
	const TArray<bool> Resolved = { true, false, true };

	CHECK_EQUALS(TEXT("No other unresolved tab, so the button is Submit"), FFailedValidationsNavigation::IsSubmitStep(Resolved, 1), true);
	CHECK_EQUALS(TEXT("Submit is greyed out while the focused tab is unresolved"), FFailedValidationsNavigation::CanSubmit(Resolved, 1), false);
	CHECK_EQUALS(TEXT("There is nothing else to go to"), FFailedValidationsNavigation::FindNextUnresolved(Resolved, 1), INDEX_NONE);
}

GROUP_TEST_CASE("FailedValidationsDialogTest", "SubmitTool::View::FailedValidationsDialog::SubmitWhenEveryTabIsResolved", "[SubmitTool][View][FailedValidationsDialog]")
{
	const TArray<bool> Resolved = { true, true };

	CHECK_EQUALS(TEXT("Every tab resolved: Submit"), FFailedValidationsNavigation::IsSubmitStep(Resolved, 0), true);
	CHECK_EQUALS(TEXT("Submit is enabled"), FFailedValidationsNavigation::CanSubmit(Resolved, 0), true);
}

GROUP_TEST_CASE("FailedValidationsDialogTest", "SubmitTool::View::FailedValidationsDialog::SingleUnresolvedTab", "[SubmitTool][View][FailedValidationsDialog]")
{
	const TArray<bool> Resolved = { false };

	CHECK_EQUALS(TEXT("A single tab is always the submit step"), FFailedValidationsNavigation::IsSubmitStep(Resolved, 0), true);
	CHECK_EQUALS(TEXT("It cannot be submitted until resolved"), FFailedValidationsNavigation::CanSubmit(Resolved, 0), false);
}

#endif
