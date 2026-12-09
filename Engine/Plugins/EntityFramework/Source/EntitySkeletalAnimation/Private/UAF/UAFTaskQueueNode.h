// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "Containers/TransactionallySafeMpscQueue.h"

#include "UAFTaskQueueNode.generated.h"

#define UE_API ENTITYSKELETALANIMATION_API

namespace UE::UAF
{
	struct FUAFTaskQueueNode;

	struct FUAFTaskQueue
	{
		using FTask = TUniqueFunction<void(FUAFAnimNode& InNode, FUAFAnimGraphUpdateContext& Context)>;

		void QueueTask(FTask&& InTask)
		{
			Queue.Enqueue(MoveTemp(InTask));
		}

	private:
		friend FUAFTaskQueueNode;

		TTransactionallySafeMpscQueue<FTask> Queue;
	};

	// Anim node shared data for handling tasks enqueued from other systems
	USTRUCT(DisplayName = "Task Queue")
	struct FUAFTaskQueueNodeDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()

		// The shared queue
		TSharedPtr<FUAFTaskQueue> Queue;

		// FUAFAnimNodeData impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	// Anim node shared data for handling events
	struct FUAFTaskQueueNode : public FUAFModifierAnimNode
	{
		typedef FUAFTaskQueueNodeDesc DescType;
		
		UE_API FUAFTaskQueueNode(FUAFAnimGraphUpdateContext& Context, const FUAFTaskQueueNodeDesc& InData);

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif
	private:
		TSharedPtr<FUAFTaskQueue> Queue;
	};
}

#undef UE_API
