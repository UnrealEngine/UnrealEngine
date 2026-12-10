// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/AttributeCurve.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "Containers/Map.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ObjectWriter.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAttributeCurveSaveScopeSubstituteTest,
	"System.Engine.Animation.AttributeCurveSaveScope.SavingMappedCurveWritesSubstitute",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAttributeCurveSaveScopeSubstituteTest::RunTest(const FString& Parameters)
{
	FFloatAnimationAttribute Value;
	Value.Value = 1.f;
	FAttributeCurve LiveCurve(FFloatAnimationAttribute::StaticStruct());
	LiveCurve.AddTypedKey(0.f, Value);
	LiveCurve.AddTypedKey(1.f, Value);
	FAttributeCurve StrippedCurve(FFloatAnimationAttribute::StaticStruct());
	StrippedCurve.AddTypedKey(0.f, Value);

	TArray<uint8> StrippedBytes;
	FObjectWriter StrippedWriter(StrippedBytes);
	StrippedCurve.Serialize(StrippedWriter);

	TMap<const FAttributeCurve*, const FAttributeCurve*> Substitutes;
	Substitutes.Add(&LiveCurve, &StrippedCurve);
	const UE::Anim::FAttributeCurveSaveScope Scope(Substitutes);
	TArray<uint8> LiveBytes;
	FObjectWriter LiveWriter(LiveBytes);
	LiveCurve.Serialize(LiveWriter);

	TestTrue(TEXT("Saving a mapped live curve writes its platform-reduced substitute"), LiveBytes == StrippedBytes);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
