// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFTaskQueueNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFTaskQueueNode)

namespace UE::UAF
{
	FUAFTaskQueueNode::FUAFTaskQueueNode(FUAFAnimGraphUpdateContext& Context, const FUAFTaskQueueNodeDesc& Data)
		: FUAFModifierAnimNode(Context)
		, Queue(Data.Queue)
	{
		InitializeAs<FUAFTaskQueueNode>(Context);
		InitializeModifier(Context, Data);
	}

	void FUAFTaskQueueNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFTaskQueue::FTask Task;
		while (Queue->Queue.Dequeue(Task))
		{
			Task(*this, Context);
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFTaskQueueNode::GetDebugName() const
	{
		static FString Name("Task Queue");
		return Name;
	}

	UStruct* FUAFTaskQueueNode::GetDebugStruct() const
	{
		return FUAFTaskQueueNodeDesc::StaticStruct();
	}
#endif

	FUAFAnimNodePtr FUAFTaskQueueNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFTaskQueueNode>(Context, *this);
	}
}
