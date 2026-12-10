// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Components/Image.h"
#include "Editor.h"
#include "Misc/ScopeExit.h"
#include "MVVMBlueprintPin.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewCondition.h"
#include "MVVMBlueprintViewEvent.h"
#include "MVVMEditorSubsystem.h"
#include "MVVMPropertyPath.h"
#include "Tests/MVVMEditorTestHelpers.h"

#if WITH_AUTOMATION_WORKER

/**
 * SetPinPathNoGraphGeneration (used when deprecating paths on load) sets the path of a new pin and updates the path of an existing pin,
 * for events and conditions.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMBlueprintViewEventConditionSetPinPathNoGraphGenerationTest, "System.Plugins.MVVM.BlueprintViewEventCondition.SetPinPathNoGraphGenerationExistingPin", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMVVMBlueprintViewEventConditionSetPinPathNoGraphGenerationTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::EditorTestHelpers;
	FScopedAllowEventsAndConditions AllowEventsAndConditions;
	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("MVVM editor subsystem"), Subsystem))
	{
		return false;
	}
	UWidgetBlueprint* WidgetBlueprint = CreateWidgetBlueprintWithImage(TEXT("WBP_EventConditionSetPinPathNoGraph"));
	if (!TestNotNull(TEXT("Widget blueprint"), WidgetBlueprint))
	{
		return false;
	}
	ON_SCOPE_EXIT{ ReleaseWidgetBlueprint(WidgetBlueprint); };
	UMVVMBlueprintView* View = Subsystem->RequestView(WidgetBlueprint);
	if (!TestNotNull(TEXT("View"), View))
	{
		return false;
	}

	const FMVVMBlueprintPropertyPath FirstPath = MakeImageBrushPath(WidgetBlueprint);
	FMVVMBlueprintPropertyPath SecondPath;
	SecondPath.SetWidgetName(TEXT("Img"));
	SecondPath.AppendPropertyPath(WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(FindFProperty<FProperty>(UImage::StaticClass(), TEXT("ColorAndOpacity"))));
	if (!TestTrue(TEXT("The test paths are different"), FirstPath != SecondPath))
	{
		return false;
	}
	const FMVVMBlueprintPinId PinId(TArray<FName>{ FName(TEXT("EventConditionTestPin")) });

	// The default event and condition have no event/condition path, so the recompiles queued by SetPinPathNoGraphGeneration report them as invalid.
	AddExpectedError(TEXT("The event path is invalid"), EAutomationExpectedErrorFlags::Contains, 0);
	AddExpectedError(TEXT("The condition path is invalid"), EAutomationExpectedErrorFlags::Contains, 0);

	UMVVMBlueprintViewEvent* Event = View->AddDefaultEvent();
	if (TestNotNull(TEXT("Event"), Event))
	{
		Event->SetPinPathNoGraphGeneration(PinId, FirstPath);
		Event->SetPinPathNoGraphGeneration(PinId, SecondPath);
		TestTrue(TEXT("The event pin has the new path"), Event->GetPinPath(PinId) == SecondPath);
		TestEqual(TEXT("The event has one saved pin"), Event->GetPins().Num(), 1);
	}

	UMVVMBlueprintViewCondition* Condition = View->AddDefaultCondition();
	if (TestNotNull(TEXT("Condition"), Condition))
	{
		Condition->SetPinPathNoGraphGeneration(PinId, FirstPath);
		Condition->SetPinPathNoGraphGeneration(PinId, SecondPath);
		TestTrue(TEXT("The condition pin has the new path"), Condition->GetPinPath(PinId) == SecondPath);
		TestEqual(TEXT("The condition has one saved pin"), Condition->GetPins().Num(), 1);
	}
	return true;
}

#endif // WITH_AUTOMATION_WORKER
