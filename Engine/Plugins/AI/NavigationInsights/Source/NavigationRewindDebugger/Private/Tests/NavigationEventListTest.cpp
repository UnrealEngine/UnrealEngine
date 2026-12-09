// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNavigationEventList.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "NavigationEventReadModel.h"
#include "Widgets/Views/STableRow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEventListActivationTest,
	"System.Navigation.Insights.Rewind.Details.EventSelectionAndActivation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEventListActivationTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddError(TEXT("Event selection coverage requires an initialized Slate application."));
		return false;
	}
	TArray<TSharedPtr<FNavigationEventRow>> Rows;
	Rows.Add(MakeShared<FNavigationEventRow>());
	Rows.Add(MakeShared<FNavigationEventRow>());
	Rows[0]->RecordingTime = 3.;
	Rows[1]->RecordingTime = 7.;
	int32 Activations = 0;
	double ActivatedTime = -1.;
	TSharedRef<SNavigationEventList> List = SNew(SNavigationEventList)
		.ListItemsSource(&Rows)
		.OnGenerateRow_Lambda([](TSharedPtr<FNavigationEventRow> Row, const TSharedRef<STableViewBase>& Owner)
		{
			return SNew(SNavigationEventTableRow, Owner);
		})
		.OnMouseButtonClick_Lambda([&Activations, &ActivatedTime](TSharedPtr<FNavigationEventRow> Row)
		{
			++Activations;
			ActivatedTime = Row->RecordingTime;
		});
	List->SetSelection(Rows[0], ESelectInfo::OnMouseClick);
	TestTrue(TEXT("Selecting an event selects it"), List->IsItemSelected(Rows[0]));
	TestEqual(TEXT("Selecting never activates the scrub delegate"), Activations, 0);
	List->SetSelection(Rows[1], ESelectInfo::OnKeyPress);
	TestTrue(TEXT("Keyboard navigation selects the event"), List->IsItemSelected(Rows[1]));
	TestEqual(TEXT("Keyboard navigation never activates the scrub delegate"), Activations, 0);
	List->Private_OnItemClicked(Rows[1]);
	TestEqual(TEXT("A click activates exactly once"), Activations, 1);
	TestEqual(TEXT("A click activates the requested event time"), ActivatedTime, 7.);
	return true;
}

#endif
