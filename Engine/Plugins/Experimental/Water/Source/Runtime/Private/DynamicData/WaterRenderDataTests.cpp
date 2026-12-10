// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicData/WaterRenderData.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaterAtlasViewIndicesTest, "Water.DynamicData.ViewIndices", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWaterAtlasViewIndicesTest::RunTest(const FString& Parameters)
{
	FWaterAtlasViewIndices Indices;
	TestEqual(TEXT("Unknown writers cannot be sampled"), Indices.Find(123u), UINT32_MAX);
	TestEqual(TEXT("Zero is a valid persistent view key"), Indices.Add(0u), 0u);
	TestEqual(TEXT("Full-width persistent keys are accepted"), Indices.Add(UINT32_MAX), 1u);
	TestEqual(TEXT("Adding the same writer preserves its index"), Indices.Add(0u), 0u);
	TestEqual(TEXT("Find uses the full persistent key"), Indices.Find(UINT32_MAX), 1u);

	TestEqual(TEXT("Keys sharing the low 16 bits stay distinct"), Indices.Add(1u << 16), 2u);
	TestEqual(TEXT("The highest key bit participates in identity"), Indices.Add(1u << 31), 3u);
	TestEqual(TEXT("Lookup preserves bit 16"), Indices.Find(1u << 16), 2u);
	TestEqual(TEXT("Lookup preserves bit 31"), Indices.Find(1u << 31), 3u);
	TestEqual(TEXT("High-bit keys do not replace the zero key"), Indices.Find(0u), 0u);

	for (uint32 Index = 4; Index < WATER_PAGE_KEY_MAX_VIEWS; ++Index)
	{
		if (!TestEqual(TEXT("Every writer gets a distinct compact index"), Indices.Add(Index), Index))
		{
			return false;
		}
	}

	TestEqual(TEXT("Exhaustion does not wrap into another writer"), Indices.Add(WATER_PAGE_KEY_MAX_VIEWS), UINT32_MAX);
	TestEqual(TEXT("Rejected writer remains absent"), Indices.Find(WATER_PAGE_KEY_MAX_VIEWS), UINT32_MAX);
	TestEqual(TEXT("Existing writer still resolves when full"), Indices.Add(UINT32_MAX), 1u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaterAtlasViewSnapshotTest, "Water.DynamicData.ViewSnapshot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWaterAtlasViewSnapshotTest::RunTest(const FString& Parameters)
{
	FWaterDataAtlasData PreviousFrame;
	PreviousFrame.OwnerViewKey = 1000u;
	PreviousFrame.ViewIndices->Add(PreviousFrame.OwnerViewKey);

	FWaterDataAtlasData OtherView = PreviousFrame;
	OtherView.OwnerViewKey = 2000u;
	TestEqual(TEXT("Copied view must be registered before reading"), OtherView.GetOwnerViewIndex(), UINT32_MAX);
	OtherView.ViewIndices->Add(OtherView.OwnerViewKey);
	TestEqual(TEXT("View copies share the frame registry"), PreviousFrame.ViewIndices->Find(OtherView.OwnerViewKey), 1u);
	TestEqual(TEXT("Copied view samples its own pages"), OtherView.GetOwnerViewIndex(), 1u);

	FWaterDataAtlasData CurrentFrame;
	CurrentFrame.OwnerViewKey = OtherView.OwnerViewKey;
	CurrentFrame.ViewIndices->Add(CurrentFrame.OwnerViewKey);
	CurrentFrame.ViewIndices->Add(PreviousFrame.OwnerViewKey);
	TestEqual(TEXT("New frame may register views in a different order"), CurrentFrame.GetOwnerViewIndex(), 0u);
	TestEqual(TEXT("History retains its original primary writer index"), PreviousFrame.GetOwnerViewIndex(), 0u);
	TestEqual(TEXT("History retains its original secondary writer index"), OtherView.GetOwnerViewIndex(), 1u);

	// A retained per-view snapshot must own the registry after the primary snapshot is released/replaced.
	PreviousFrame = FWaterDataAtlasData();
	TestEqual(TEXT("Retained snapshot keeps the registry alive"), OtherView.GetOwnerViewIndex(), 1u);
	return true;
}

#endif
