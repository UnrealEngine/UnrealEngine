// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/AnimTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimSyncMarkerLoadedGuidTest
	, "System.Engine.Animation.SyncMarker.LoadedGuidIsDeterministic"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimSyncMarkerLoadedGuidTest::RunTest(const FString& Parameters)
{
	FAnimSyncMarker WithoutGuid;
	WithoutGuid.MarkerName = FName("LeftFoot");
	WithoutGuid.Time = 0.5f;

	FAnimSyncMarker WithGuid = WithoutGuid;
	WithGuid.Guid = FGuid(1, 2, 3, 4);

	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes);
		WithoutGuid.Serialize(Writer);
		WithoutGuid.Serialize(Writer);
		WithGuid.Serialize(Writer);
	}

	auto LoadMarkers = [&Bytes]()
	{
		TArray<FAnimSyncMarker> Markers;
		Markers.SetNum(3);
		FMemoryReader Reader(Bytes);
		for (FAnimSyncMarker& Marker : Markers)
		{
			Marker.Serialize(Reader);
		}
		return Markers;
	};

	const TArray<FAnimSyncMarker> FirstLoad = LoadMarkers();
	const TArray<FAnimSyncMarker> SecondLoad = LoadMarkers();

	TestTrue(TEXT("Missing Guid is generated on load"), FirstLoad[0].Guid.IsValid() && FirstLoad[1].Guid.IsValid());
	TestEqual(TEXT("Same bytes load to the same Guid"), FirstLoad[0].Guid, SecondLoad[0].Guid);
	TestNotEqual(TEXT("Identical markers in one owner get distinct Guids"), FirstLoad[0].Guid, FirstLoad[1].Guid);
	TestEqual(TEXT("Saved Guid is kept"), FirstLoad[2].Guid, WithGuid.Guid);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
