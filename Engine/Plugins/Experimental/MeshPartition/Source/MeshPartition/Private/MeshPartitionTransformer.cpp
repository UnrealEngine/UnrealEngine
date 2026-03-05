// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionTransformer.h"

#include "MeshPartitionMeshData.h"

namespace UE::MeshPartition
{

namespace MeshPartitionTransformerLocals
{
	
} // namespace MeshPartitionTransformerLocals

FTransformerContext::~FTransformerContext()
{
	bWasCancelled = true;

	if (JoinTask.IsValid() && !JoinTask.IsCompleted())
	{
		if (IsInGameThread())
		{
			WaitOnGameThread(*this);
		}
		else
		{
			JoinTask.Wait();
		}
	}
}

void WaitOnGameThread(const FTransformerContext& InTransformerContext)
{
	UE::Tasks::FTask WaitTask = UE::Tasks::Launch(TEXT("WaitOnGameThread_Task"), []() {},
												  UE::Tasks::Prerequisites(InTransformerContext.JoinTask),
												  UE::Tasks::ETaskPriority::Normal,
												  UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);

	WaitTask.Wait();
}

} // namespace UE::MeshPartition
