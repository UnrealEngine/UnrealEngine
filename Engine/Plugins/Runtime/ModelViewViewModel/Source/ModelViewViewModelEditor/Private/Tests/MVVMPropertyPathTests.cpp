// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Misc/ScopeExit.h"
#include "MVVMPropertyPath.h"
#include "Tests/MVVMEditorTestHelpers.h"

#if WITH_AUTOMATION_WORKER

/**
 * GetCompleteFields returns no field for a path without a source (ex: the destination of a new binding), and resolves a valid path.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMPropertyPathCompleteFieldsOfEmptyPathTest, "System.Plugins.MVVM.PropertyPath.CompleteFieldsOfEmptyPath", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMVVMPropertyPathCompleteFieldsOfEmptyPathTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::EditorTestHelpers;
	UWidgetBlueprint* WidgetBlueprint = CreateWidgetBlueprintWithImage(TEXT("WBP_PropertyPathCompleteFields"));
	if (!TestNotNull(TEXT("Widget blueprint"), WidgetBlueprint))
	{
		return false;
	}
	ON_SCOPE_EXIT{ ReleaseWidgetBlueprint(WidgetBlueprint); };

	const FMVVMBlueprintPropertyPath EmptyPath;
	TestEqual(TEXT("Complete fields of an empty path"), EmptyPath.GetCompleteFields(WidgetBlueprint).Num(), 0);
	TestEqual(TEXT("Complete fields of an empty path (display)"), EmptyPath.GetCompleteFields(WidgetBlueprint, true).Num(), 0);

	TestEqual(TEXT("Complete fields of Img.Brush"), MakeImageBrushPath(WidgetBlueprint).GetCompleteFields(WidgetBlueprint).Num(), 2);
	return true;
}

#endif // WITH_AUTOMATION_WORKER
