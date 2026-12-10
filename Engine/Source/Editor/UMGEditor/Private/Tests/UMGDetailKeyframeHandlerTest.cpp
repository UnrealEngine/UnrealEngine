// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/UMGDetailKeyframeHandler.h"
#include "Misc/AutomationTest.h"
#include "WidgetBlueprintEditor.h"

#if WITH_DEV_AUTOMATION_TESTS

// The details panel can outlive the widget blueprint editor that owns its keyframe handler.
// A handler whose editor has expired reports that keying is disabled.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUMGDetailKeyframeHandlerExpiredEditorTest,
	"Editor.UMG.Animation.DetailKeyframeHandler.ExpiredEditorIsNotKeyable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUMGDetailKeyframeHandlerExpiredEditorTest::RunTest(const FString& Parameters)
{
	TSharedRef<FUMGDetailKeyframeHandler> Handler = MakeShared<FUMGDetailKeyframeHandler>(TSharedPtr<FWidgetBlueprintEditor>());
	TestFalse(TEXT("Keying is disabled without an editor"), Handler->IsPropertyKeyingEnabled());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
