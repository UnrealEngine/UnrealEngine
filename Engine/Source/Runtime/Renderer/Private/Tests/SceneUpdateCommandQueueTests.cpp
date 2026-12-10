// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SceneUpdateCommandQueue.h"

namespace UE::SceneUpdateCommandQueueTests
{
	struct FTestSceneInfo
	{
		using FPersistentId = int32;

		int32 GetPersistentIndex() const
		{
			return PersistentIndex;
		}

		int32 PersistentIndex = INDEX_NONE;
	};

	enum class ETestDirtyFlags : uint32
	{
		None = 0,
		Data = 1u << 0,
	};
	ENUM_CLASS_FLAGS(ETestDirtyFlags);

	enum class ETestUpdateId : uint32
	{
		Owned,
		Data,
		MAX
	};

	using FTestQueue = TSceneUpdateCommandQueue<FTestSceneInfo, ETestDirtyFlags, ETestUpdateId>;

	/** Move-only, as a payload its consumer moves out. */
	struct FOwnedPayload : public FTestQueue::TPayloadBase<ETestUpdateId::Owned, ETestDirtyFlags::None>
	{
		explicit FOwnedPayload(int32 InValue)
			: Value(MakeUnique<int32>(InValue))
		{
		}

		TUniquePtr<int32> Value;
	};

	struct FDataPayload : public FTestQueue::TPayloadBase<ETestUpdateId::Data, ETestDirtyFlags::Data>
	{
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneUpdateCommandQueueMutableRangeViewTest, "System.Renderer.SceneUpdateCommandQueue.MutableRangeView",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSceneUpdateCommandQueueMutableRangeViewTest::RunTest(const FString& Parameters)
{
	using namespace UE::SceneUpdateCommandQueueTests;

	FTestSceneInfo Live{ .PersistentIndex = 0 };
	FTestSceneInfo Deleted{ .PersistentIndex = 1 };

	FTestQueue Queue;
	Queue.Enqueue(&Live, FOwnedPayload(1));
	Queue.Enqueue(&Live, FOwnedPayload(2));
	Queue.Enqueue(&Deleted, FOwnedPayload(3));
	Queue.EnqueueDelete(&Deleted);

	TestTrue(TEXT("The iterator finds a payload the iteration doesn't skip"), bool(Queue.GetIterator<FOwnedPayload>()));

	TArray<int32> MovedValues;
	for (auto Item : Queue.GetMutableRangeView<FOwnedPayload>())
	{
		TUniquePtr<int32> Value = MoveTemp(Item.Payload.Value);
		MovedValues.Add(*Value);
		TestTrue(TEXT("The payload belongs to the live object"), Item.SceneInfo == &Live);
	}

	const bool bMovedNewestLivePayload = (MovedValues.Num() == 1) && (MovedValues[0] == 2);
	TestTrue(TEXT("A deleted object's payload is skipped, and the newest payload of an object replaces the older one"), bMovedNewestLivePayload);

	for (auto Item : Queue.GetRangeView<FOwnedPayload>())
	{
		TestFalse(TEXT("The consumer moved the payload out"), Item.Payload.Value.IsValid());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneUpdateCommandQueueDeletedOnlyTest, "System.Renderer.SceneUpdateCommandQueue.DeletedOnlyIteratesNothing",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSceneUpdateCommandQueueDeletedOnlyTest::RunTest(const FString& Parameters)
{
	using namespace UE::SceneUpdateCommandQueueTests;

	FTestSceneInfo Deleted{ .PersistentIndex = 0 };

	FTestQueue Queue;
	Queue.Enqueue(&Deleted, FOwnedPayload(1));
	Queue.EnqueueDelete(&Deleted);

	TestEqual(TEXT("A deleted object's payload still counts"), Queue.GetNumItems<FOwnedPayload>(), 1);
	TestFalse(TEXT("The iterator skips a deleted object's payload"), bool(Queue.GetIterator<FOwnedPayload>()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneUpdateCommandQueueDirtyFlagsTest, "System.Renderer.SceneUpdateCommandQueue.DirtyFlags",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSceneUpdateCommandQueueDirtyFlagsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SceneUpdateCommandQueueTests;

	FTestSceneInfo DataOnly{ .PersistentIndex = 0 };
	FTestSceneInfo Dirty{ .PersistentIndex = 1 };

	FTestQueue Queue;
	Queue.Enqueue(&DataOnly, FOwnedPayload(1));
	Queue.Enqueue(&Dirty, FOwnedPayload(2));
	Queue.Enqueue(&Dirty, FDataPayload());

	const FTestQueue::FUpdateCommand* DataOnlyCommand = Queue.FindCommand(&DataOnly);
	const FTestQueue::FUpdateCommand* DirtyCommand = Queue.FindCommand(&Dirty);
	if (!TestNotNull(TEXT("Both objects have a command"), DataOnlyCommand) || !TestNotNull(TEXT("Both objects have a command"), DirtyCommand))
	{
		return false;
	}

	TestTrue(TEXT("Payloads without dirty flags leave the command clean"), DataOnlyCommand->GetDirtyFlags() == ETestDirtyFlags::None);
	TestTrue(TEXT("A payload's dirty flags mark its command"), DirtyCommand->GetDirtyFlags() == ETestDirtyFlags::Data);
	return true;
}

#endif
