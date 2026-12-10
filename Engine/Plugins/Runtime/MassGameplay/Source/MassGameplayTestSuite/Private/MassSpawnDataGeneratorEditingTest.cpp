// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityEQSSpawnPointsGenerator.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassSpawnDataGeneratorCustomSeedEditableTest, "System.Mass.SpawnDataGenerator.CustomSeedEditable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMassSpawnDataGeneratorCustomSeedEditableTest::RunTest(const FString& Parameters)
{
	// RandomSelectionSeed is edited only when bUseCustomSeed is set, so both must be editable as the Details panel and
	// set_editor_property edit them
	TStrongObjectPtr<UMassEntityEQSSpawnPointsGenerator> Generator(NewObject<UMassEntityEQSSpawnPointsGenerator>(GetTransientPackage()));
	const FBoolProperty* UseCustomSeedProperty = FindFProperty<FBoolProperty>(UMassEntitySpawnDataGeneratorBase::StaticClass(), TEXT("bUseCustomSeed"));
	const FIntProperty* SeedProperty = FindFProperty<FIntProperty>(UMassEntitySpawnDataGeneratorBase::StaticClass(), TEXT("RandomSelectionSeed"));
	if (!TestNotNull(TEXT("bUseCustomSeed property"), UseCustomSeedProperty) || !TestNotNull(TEXT("RandomSelectionSeed property"), SeedProperty))
	{
		return false;
	}

	TestTrue(TEXT("bUseCustomSeed is editable"), UseCustomSeedProperty->HasAnyPropertyFlags(CPF_Edit));
	TestTrue(TEXT("bUseCustomSeed is the seed's inline edit condition toggle"), UseCustomSeedProperty->HasMetaData(TEXT("InlineEditConditionToggle")));

	bool bUseCustomSeed = true;
	TestEqual(TEXT("bUseCustomSeed can be set as set_editor_property sets it"),
		PropertyAccessUtil::SetPropertyValue_Object(UseCustomSeedProperty, Generator.Get(), UseCustomSeedProperty, &bUseCustomSeed, INDEX_NONE,
			PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default),
		EPropertyAccessResultFlags::Success);
	TestTrue(TEXT("bUseCustomSeed set"), UseCustomSeedProperty->GetPropertyValue_InContainer(Generator.Get()));

	int32 Seed = 1234;
	TestEqual(TEXT("RandomSelectionSeed can then be set"),
		PropertyAccessUtil::SetPropertyValue_Object(SeedProperty, Generator.Get(), SeedProperty, &Seed, INDEX_NONE,
			PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default),
		EPropertyAccessResultFlags::Success);
	TestEqual(TEXT("RandomSelectionSeed set"), SeedProperty->GetPropertyValue_InContainer(Generator.Get()), 1234);

	return true;
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
