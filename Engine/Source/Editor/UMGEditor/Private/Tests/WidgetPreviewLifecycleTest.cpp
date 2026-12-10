// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Preview/WidgetPreviewLifecycle.h"

#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Misc/AutomationTest.h"
#include "UObject/NameTypes.h"
#include "UObject/UObjectGlobals.h"

#if WITH_AUTOMATION_WORKER

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWidgetPreviewReentryUsesUnoccupiedInstanceNameTest,
	"System.Editor.UMG.WidgetPreview.ReentryUsesUnoccupiedInstanceName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWidgetPreviewReentryUsesUnoccupiedInstanceNameTest::RunTest(const FString& Parameters)
{
	UBlueprint* PreviewOuter = NewObject<UBlueprint>();
	const FName InitialPreviewName =
		UE::UMG::Editor::Private::MakeWidgetPreviewInstanceName(PreviewOuter, UBlueprintGeneratedClass::StaticClass());

	// Exiting preview releases references but does not synchronously collect the widget and its nested
	// ViewModel instances. A ViewModel Blueprint compile can change one of those nested objects to a
	// REINST_ class, so re-entry must not reuse the still-occupied object path.
	UBlueprint* StalePreviewObject = NewObject<UBlueprint>(PreviewOuter, InitialPreviewName);
	if (!TestNotNull(TEXT("A stale preview object occupies the previous instance path"), StalePreviewObject))
	{
		return false;
	}

	const FName ReentryPreviewName =
		UE::UMG::Editor::Private::MakeWidgetPreviewInstanceName(PreviewOuter, UBlueprintGeneratedClass::StaticClass());
	TestNotEqual(
		TEXT("Re-entering preview chooses a name that cannot collide with the stale preview object"),
		ReentryPreviewName,
		InitialPreviewName);

	return true;
}

#endif // WITH_AUTOMATION_WORKER
