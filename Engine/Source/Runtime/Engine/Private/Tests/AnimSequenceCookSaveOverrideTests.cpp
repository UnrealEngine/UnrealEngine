// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/AnimSequence.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/AutomationTest.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/ObjectSaveOverride.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAnimSequenceCookSaveOverrideRawCurveDataTest,
	"System.Engine.Animation.AnimSequence.CookSaveOmitsRawCurveData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimSequenceCookSaveOverrideRawCurveDataTest::RunTest(const FString& Parameters)
{
	UAnimSequence* Sequence = NewObject<UAnimSequence>();
	FObjectSaveContextData SaveContextData;
	SaveContextData.TargetPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	Sequence->CollectSaveOverrides(FObjectCollectSaveOverridesContext(SaveContextData));

	// Looked up by name: GET_MEMBER_NAME_CHECKED would need deprecation warnings disabled.
	const FFieldPath RawCurveDataPath(FindFProperty<FProperty>(UAnimSequence::StaticClass(), FName("RawCurveData")));
	const FObjectSaveOverride* SaveOverride = SaveContextData.SaveOverrides.Find(Sequence);
	const FPropertySaveOverride* RawCurveDataOverride = SaveOverride
		? SaveOverride->PropOverrides.FindByPredicate([&RawCurveDataPath](const FPropertySaveOverride& Override) { return Override.PropertyPath == RawCurveDataPath; })
		: nullptr;

	TestTrue(TEXT("A cook save omits RawCurveData through a transient save override"),
		RawCurveDataOverride && RawCurveDataOverride->bMarkTransient);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
