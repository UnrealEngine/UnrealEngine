// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodes/UAFPrimeInstanceNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

namespace UE::UAF
{
	FUAFPrimeInstanceNode::FUAFPrimeInstanceNode(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePrimedInstanceDataArray&& InPrimedInstanceData)
		: FUAFAnimNode(Context)
		, PrimedInstanceData(MoveTemp(InPrimedInstanceData))
	{
		InitializeAs<FUAFPrimeInstanceNode>(Context);
		SetPostAnimOp(FUAFNullAnimOp::Get());
	}

	void FUAFPrimeInstanceNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFPrimeInstanceNode* That = static_cast<FUAFPrimeInstanceNode*>(This);
		for (FUAFAnimNodePrimedInstanceData& DescData : That->PrimedInstanceData)
		{
			DescData.Data.AddStructReferencedObjects(Collector);
		}
	}

	FUAFAnimNodePtr FUAFPrimeInstanceNode::CreatePrimedInstance(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeDesc& NodeDesc)
	{
		FUAFAnimNodePrimedInstanceDataScope PrimedScope(Context, PrimedInstanceData);
		TUAFScopedTypeGuard<FUAFAnimNodePrimedInstanceDataScope> PrimedScopeGuard(Context, &PrimedScope);
		return NodeDesc.CreateInstance(Context);
	}

#if UAF_TRACE_ENABLED
	FString FUAFPrimeInstanceNode::GetDebugName() const
	{
		return TEXT("Prime Instance");
	}

	UStruct* FUAFPrimeInstanceNode::GetDebugStruct() const
	{
		return FUAFAnimNodeDesc::StaticStruct();
	}
#endif
}
