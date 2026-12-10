// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Framework/Docking/TabManager.h"

// Tests for restoring docking layouts from JSON (Framework/Docking): saved layouts with invalid content
// (sidebar tab without location, top-level node that is not an area) used to fail a check, and are now repaired or skipped.

namespace UE::Slate::Test::DockingLayout
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	/** Builds the JSON of a layout with a primary area holding one stack with one opened tab. */
	TSharedRef<FJsonObject> MakeLayoutJson(TSharedPtr<FJsonObject>& OutStack, TSharedPtr<FJsonObject>& OutTab)
	{
		TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout(TEXT("SlateDockingLayoutTest_Layout"))
			->AddArea
			(
				FTabManager::NewPrimaryArea()
				->Split
				(
					FTabManager::NewStack()
					->AddTab(TEXT("SlateDockingLayoutTest_Tab"), ETabState::OpenedTab)
				)
			);

		TSharedRef<FJsonObject> Json = Layout->ToJson();
		const TSharedPtr<FJsonObject> Area = Json->GetArrayField(TEXT("Areas"))[0]->AsObject();
		OutStack = Area->GetArrayField(TEXT("nodes"))[0]->AsObject();
		OutTab = OutStack->GetArrayField(TEXT("Tabs"))[0]->AsObject();
		return Json;
	}
}

// Restoring a layout tab saved as "SidebarTab" without a valid sidebar location failed a check() in FStack::AddTab.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateDockingLayoutSidebarTabWithoutLocationTest, "Slate.Docking.Layout.SidebarTabWithoutLocation", UE::Slate::Test::DockingLayout::TestFlags)
bool FSlateDockingLayoutSidebarTabWithoutLocationTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::DockingLayout;

	TSharedPtr<FJsonObject> Stack;
	TSharedPtr<FJsonObject> Tab;
	TSharedRef<FJsonObject> Json = MakeLayoutJson(Stack, Tab);
	Tab->SetStringField(TEXT("TabState"), TEXT("SidebarTab"));
	Tab->RemoveField(TEXT("SidebarLocation"));

	AddExpectedMessage(TEXT("is saved as a sidebar tab without a valid sidebar location"), EAutomationExpectedMessageFlags::Contains, 1);
	TSharedPtr<FTabManager::FLayout> Layout = FTabManager::FLayout::NewFromJson(Json);
	if (!TestTrue(TEXT("The layout was parsed"), Layout.IsValid()))
	{
		return false;
	}

	TSharedPtr<FJsonObject> RoundTripStack;
	TSharedPtr<FJsonObject> RoundTripTab;
	{
		TSharedRef<FJsonObject> RoundTrip = Layout->ToJson();
		const TSharedPtr<FJsonObject> Area = RoundTrip->GetArrayField(TEXT("Areas"))[0]->AsObject();
		RoundTripStack = Area->GetArrayField(TEXT("nodes"))[0]->AsObject();
		RoundTripTab = RoundTripStack->GetArrayField(TEXT("Tabs"))[0]->AsObject();
	}
	TestEqual(TEXT("The tab is restored as an opened tab"), RoundTripTab->GetStringField(TEXT("TabState")), FString(TEXT("OpenedTab")));
	return true;
}

// FLayout::NewFromJson static-cast every top-level node to FArea without checking its type.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateDockingLayoutNonAreaTopLevelNodeTest, "Slate.Docking.Layout.NonAreaTopLevelNodeIsIgnored", UE::Slate::Test::DockingLayout::TestFlags)
bool FSlateDockingLayoutNonAreaTopLevelNodeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::DockingLayout;

	TSharedPtr<FJsonObject> Stack;
	TSharedPtr<FJsonObject> Tab;
	TSharedRef<FJsonObject> Json = MakeLayoutJson(Stack, Tab);

	// Replace the top-level area with its stack.
	TArray<TSharedPtr<FJsonValue>> Areas;
	Areas.Add(MakeShared<FJsonValueObject>(Stack));
	Json->SetArrayField(TEXT("Areas"), Areas);

	AddExpectedMessage(TEXT("is not an area and will be ignored"), EAutomationExpectedMessageFlags::Contains, 1);
	TSharedPtr<FTabManager::FLayout> Layout = FTabManager::FLayout::NewFromJson(Json);
	if (!TestTrue(TEXT("The layout was parsed"), Layout.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("The non-area top-level node is not stored as an area"), Layout->GetAreas().Num(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
