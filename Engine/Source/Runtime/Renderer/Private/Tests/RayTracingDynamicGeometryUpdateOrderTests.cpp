// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "RayTracing/RayTracingDynamicGeometryUpdateOrder.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRayTracingExternalRequestMergeTest,
	"System.Renderer.RayTracing.ExternalRequestMerge",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace UE::RayTracing::DynamicGeometry::Tests
{
	FUpdateRank Frame(uint64 LastUpdatedFrame, uint32 NumUpdatesSinceLastBuild = 0)
	{
		return FUpdateRank{ LastUpdatedFrame, NumUpdatesSinceLastBuild, 0.0f };
	}

	FUpdateRank Priority(float Value)
	{
		return FUpdateRank{ 0, 0, Value };
	}

	FMergedUpdate In(int32 Index)
	{
		return FMergedUpdate{ Index, false };
	}

	FMergedUpdate Ex(int32 Index)
	{
		return FMergedUpdate{ Index, true };
	}

	FString ToString(TConstArrayView<FMergedUpdate> Order)
	{
		FString Result;
		for (const FMergedUpdate& Step : Order)
		{
			Result += FString::Printf(TEXT("%s%d "), Step.bExternal ? TEXT("E") : TEXT("I"), Step.Index);
		}
		return Result.TrimEnd();
	}
}

bool FRayTracingExternalRequestMergeTest::RunTest(const FString& Parameters)
{
	using namespace UE::RayTracing::DynamicGeometry;
	using namespace UE::RayTracing::DynamicGeometry::Tests;

	const auto Check = [this](const TCHAR* Name, TConstArrayView<FUpdateRank> Internal, TConstArrayView<FUpdateRank> External, bool bPriorityBased, TConstArrayView<FMergedUpdate> Expected)
	{
		TArray<FMergedUpdate, SceneRenderingAllocator> Order;
		MergeRefitOrder(Internal, External, bPriorityBased, Order);
		TestEqual(Name, ToString(Order), ToString(Expected));
	};

	// The rank rule itself, as the manager sorts its own requests.
	TestTrue(TEXT("Older frame first"), IsUpdatedBefore(Frame(1), Frame(2), false));
	TestFalse(TEXT("Newer frame later"), IsUpdatedBefore(Frame(2), Frame(1), false));
	TestTrue(TEXT("Same frame: more updates since build first"), IsUpdatedBefore(Frame(5, 3), Frame(5, 1), false));
	TestFalse(TEXT("Equal keys are not ordered"), IsUpdatedBefore(Frame(5, 3), Frame(5, 3), false));
	TestTrue(TEXT("Priority mode: lower priority first"), IsUpdatedBefore(Priority(0.1f), Priority(0.2f), true));
	TestFalse(TEXT("Priority mode ignores frames"), IsUpdatedBefore(FUpdateRank{ 1, 0, 0.5f }, FUpdateRank{ 9, 0, 0.2f }, true));

	Check(TEXT("Both empty"), {}, {}, false, {});
	Check(TEXT("No external: identity"), { Frame(1), Frame(2), Frame(3) }, {}, false, { In(0), In(1), In(2) });
	Check(TEXT("No internal: externals sorted"), {}, { Frame(3), Frame(1), Frame(2) }, false, { Ex(1), Ex(2), Ex(0) });

	Check(TEXT("Interleaved by frame"), { Frame(1), Frame(3), Frame(5) }, { Frame(4), Frame(2) }, false,
		{ In(0), Ex(1), In(1), Ex(0), In(2) });

	Check(TEXT("Ties: internal first, externals stable"), { Frame(2), Frame(2) }, { Frame(2), Frame(2) }, false,
		{ In(0), In(1), Ex(0), Ex(1) });

	Check(TEXT("Same frame: more updates since build first across sides"), { Frame(4, 2) }, { Frame(4, 5), Frame(4, 1) }, false,
		{ Ex(0), In(0), Ex(1) });

	Check(TEXT("Priority mode"), { Priority(0.2f), Priority(0.6f) }, { Priority(0.7f), Priority(0.1f), Priority(0.4f) }, true,
		{ Ex(1), In(0), Ex(2), In(1), Ex(0) });

	// The helper never reorders internal requests.
	Check(TEXT("Internal order preserved"), { Frame(5), Frame(1) }, { Frame(3) }, false, { Ex(0), In(0), In(1) });

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
