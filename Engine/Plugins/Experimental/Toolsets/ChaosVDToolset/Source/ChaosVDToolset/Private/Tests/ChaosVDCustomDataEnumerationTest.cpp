// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosVDRecording.h"
#include "DataWrappers/ChaosVDCollisionDataWrappers.h"
#include "DataWrappers/ChaosVDParticleExtraDataContainer.h"
#include "UObject/StructOnScope.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDCustomDataEnumerationTest,
	"ChaosVDToolset.Engine.CustomDataEnumeration",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDCustomDataEnumerationTest::RunTest(const FString& Parameters)
{
	FChaosVDCustomFrameData EmptyData;
	int32 EmptyVisits = 0;
	EmptyData.ForEachData([&EmptyVisits](FName, const FStructOnScope&) { ++EmptyVisits; });
	TestEqual(TEXT("An empty frame visits nothing"), EmptyVisits, 0);

	FChaosVDCustomFrameData FrameData;
	FrameData.GetOrAddDefaultData<FChaosVDParticleExtraDataContainer>();
	FrameData.GetOrAddDefaultData<FChaosVDCollisionChannelsInfoContainer>();

	TMap<FName, const UStruct*> Visited;
	FrameData.ForEachData([&Visited](FName TypeName, const FStructOnScope& Data)
	{
		Visited.Add(TypeName, Data.GetStruct());
	});

	TestEqual(TEXT("Both containers are visited"), Visited.Num(), 2);

	const UStruct* const* ExtraDataStruct = Visited.Find(TEXT("ChaosVDParticleExtraDataContainer"));
	TestTrue(TEXT("The extra data container is listed by its type name"), ExtraDataStruct != nullptr);
	if (ExtraDataStruct)
	{
		TestTrue(TEXT("The extra data container carries its struct"), *ExtraDataStruct == FChaosVDParticleExtraDataContainer::StaticStruct());
	}

	const UStruct* const* ChannelsStruct = Visited.Find(TEXT("ChaosVDCollisionChannelsInfoContainer"));
	TestTrue(TEXT("The channels container is listed by its type name"), ChannelsStruct != nullptr);
	if (ChannelsStruct)
	{
		TestTrue(TEXT("The channels container carries its struct"), *ChannelsStruct == FChaosVDCollisionChannelsInfoContainer::StaticStruct());
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
