// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/StaticMesh.h"
#include "InstancedStaticMeshSceneProxyDesc.h"
#include "Mass/EntityFragments.h"
#include "Math/Box.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Matrix.h"
#include "Math/Quat.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassEngineMeshUtils.h"
#include "Templates/SharedPointer.h"
#include "UObject/UObjectGlobals.h"

namespace MassEngineISMBoundsTests
{

/** Slot counts on both sides of one range of the bounds walk (4096 slots) and of its parallel threshold (16384 slots). */
constexpr int32 SlotCounts[] = { 3, 4095, 4096, 4097, 20000 };

/** The outlier instance takes the first and the last slot of every range of this size in turn, so each end of each range holds the extreme once. */
constexpr int32 WalkRangeSize = 4096;

constexpr double OutlierCoordinateCm = 1000000.0;

/** Keeps every live instance away from the origin, where a tombstoned slot sits. */
constexpr double InstanceOffsetCm = 5000.0;

static FMatrix MakeInstanceMatrix(const int32 SlotIndex, const int32 OutlierSlotIndex)
{
	if (SlotIndex == OutlierSlotIndex)
	{
		return FTransform(FVector(OutlierCoordinateCm)).ToMatrixWithScale();
	}

	const FVector Location(
		InstanceOffsetCm + static_cast<double>(SlotIndex) * 10.0,
		InstanceOffsetCm + static_cast<double>(SlotIndex % 97) * 30.0,
		InstanceOffsetCm + static_cast<double>(SlotIndex % 13) * 50.0);
	return FTransform(Location).ToMatrixWithScale();
}

} // namespace MassEngineISMBoundsTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineISMBoundsMatchSerialUnionTest, "System.Engine.Mass.MassEngine.ISMGroup.BoundsMatchSerialUnionAcrossRanges"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineISMBoundsMatchSerialUnionTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineISMBoundsTests;

	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UTEST_NOT_NULL(TEXT("The engine cube mesh"), Mesh);
	const FBox InstanceBounds = Mesh->GetBounds().GetBox();

	const FTransform GroupTransforms[] =
		{
			FTransform::Identity,
			FTransform(FRotator(0.0, 30.0, 0.0).Quaternion(), FVector(100.0, -200.0, 300.0), FVector(2.0)),
		};

	for (const FTransform& GroupTransform : GroupTransforms)
	{
		const FMatrix GroupMatrix = GroupTransform.ToMatrixWithScale();
		FTransformFragment TransformFragment;
		TransformFragment.SetTransform(GroupTransform);

		for (const int32 SlotCount : SlotCounts)
		{
			TArray<int32> OutlierSlots;
			for (int32 RangeStartSlot = 0; RangeStartSlot < SlotCount; RangeStartSlot += WalkRangeSize)
			{
				OutlierSlots.Add(RangeStartSlot);
				OutlierSlots.Add(FMath::Min(RangeStartSlot + WalkRangeSize, SlotCount) - 1);
			}

			for (const int32 OutlierSlotIndex : OutlierSlots)
			{
				const TSharedRef<FInstancedStaticMeshSceneProxyDesc> SceneProxyDesc = MakeShared<FInstancedStaticMeshSceneProxyDesc>();
				SceneProxyDesc->StaticMesh = Mesh;
				FMassRenderISMFragment RenderISMFragment(SceneProxyDesc);

				FBox ExpectedLocalBox(ForceInit);
				FBox ExpectedWorldBox(ForceInit);
				for (int32 SlotIndex = 0; SlotIndex < SlotCount; ++SlotIndex)
				{
					// Two tombstones, neither on the first or the last slot of a range, so every outlier slot stays live.
					const bool bTombstone = SlotIndex == 1 || SlotIndex == SlotCount / 2;
					const FMatrix InstanceMatrix = bTombstone ? UE::MassEngine::Mesh::GetTombstoneMatrix() : MakeInstanceMatrix(SlotIndex, OutlierSlotIndex);
					RenderISMFragment.PerInstanceSMData.Add(FInstancedStaticMeshInstanceData(InstanceMatrix));
					if (!bTombstone)
					{
						++RenderISMFragment.NumLiveInstances;
						ExpectedLocalBox += InstanceBounds.TransformBy(InstanceMatrix);
						ExpectedWorldBox += InstanceBounds.TransformBy(InstanceMatrix * GroupMatrix);
					}
				}

				FBoxSphereBounds LocalBounds;
				FBoxSphereBounds WorldBounds;
				UE::MassEngine::Mesh::CalculateInstancedStaticMeshBounds(TransformFragment, RenderISMFragment, LocalBounds, WorldBounds);

				if (!(LocalBounds == FBoxSphereBounds(ExpectedLocalBox)) || !(WorldBounds == FBoxSphereBounds(ExpectedWorldBox)))
				{
					AddError(FString::Printf(TEXT("Bounds differ from the serial union with %d slots, the outlier in slot %d, group transform %ls"),
						SlotCount, OutlierSlotIndex, GroupTransform.Equals(FTransform::Identity) ? TEXT("identity") : TEXT("rotated and scaled")));
					return false;
				}
			}
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
