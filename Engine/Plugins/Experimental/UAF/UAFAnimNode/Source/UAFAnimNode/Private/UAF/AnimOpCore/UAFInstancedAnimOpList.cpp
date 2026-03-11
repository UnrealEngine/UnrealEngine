// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOpCore/UAFInstancedAnimOpList.h"

#include "UAF/AnimOpCore/UAFAnimOp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFInstancedAnimOpList)

namespace UE::UAF
{
	FUAFInstancedAnimOpList::FUAFInstancedAnimOpList(const TArray<FUAFAnimOp*>& InAnimOps)
	{
		for (const FUAFAnimOp* AnimOp : InAnimOps)
		{
			const UScriptStruct* AnimOpType = AnimOp->GetStruct();

			AnimOps.Add(FInstancedStruct(AnimOpType));
			AnimOpType->CopyScriptStruct(AnimOps.Last().GetMutableMemory(), AnimOp);
		}
	}
}
