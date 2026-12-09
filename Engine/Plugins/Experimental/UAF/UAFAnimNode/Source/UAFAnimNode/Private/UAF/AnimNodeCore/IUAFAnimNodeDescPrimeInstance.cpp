// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodeCore/IUAFAnimNodeDescPrimeInstance.h"

#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(IUAFAnimNodeDescPrimeInstance)

namespace UE::UAF
{
	FUAFAnimNodePrimedInstanceDataScope::FUAFAnimNodePrimedInstanceDataScope(FUAFAnimGraphUpdateContext& Context, TArrayView<FUAFAnimNodePrimedInstanceData> InPrimedInstanceData)
		: PrimedInstanceData(InPrimedInstanceData)
		, ParentScope(Context.FindScoped<FUAFAnimNodePrimedInstanceDataScope>())
	{
	}
}

namespace UE::UAF::AnimNodePrimeInstance
{
	bool PrimeInstance(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeDesc& NodeDesc, FUAFAnimNodePrimedInstanceDataArray& OutPrimedInstanceData, bool& bOutSupported)
	{
		bOutSupported = false;

		// The walk FUAFAnimNodeDesc::FindInterface does, except every descriptor that answers is visited, outermost first
		FUAFAnimNodeDescVisitorStack VisitorStack;
		VisitorStack.Add(const_cast<FUAFAnimNodeDesc*>(&NodeDesc));
		while (!VisitorStack.IsEmpty())
		{
			FUAFAnimNodeDesc* VisitedDesc = VisitorStack.Pop(EAllowShrinking::No);
			if (VisitedDesc == nullptr) [[unlikely]]
			{
				continue;
			}

			void* PrimeInterface = VisitedDesc->GetInterface(IUAFAnimNodeDescPrimeInstance::InterfaceId, VisitorStack);
			if (PrimeInterface == nullptr)
			{
				continue;
			}

			bOutSupported = true;
			FUAFAnimNodePrimedInstanceData CandidateData;
			CandidateData.PrimingDesc = VisitedDesc;
			if (!static_cast<const IUAFAnimNodeDescPrimeInstance*>(PrimeInterface)->PrimeInstance(Context, CandidateData))
			{
				return false;
			}
			OutPrimedInstanceData.Add(MoveTemp(CandidateData));
		}
		return true;
	}

	const FUAFAnimNodePrimedInstanceData* ConsumeFromScope(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeDesc* NodeDesc)
	{
		// A host nested under another pushes its own scope, so the data can sit in an enclosing one
		for (const FUAFAnimNodePrimedInstanceDataScope* PrimedScope = Context.FindScoped<FUAFAnimNodePrimedInstanceDataScope>(); PrimedScope != nullptr; PrimedScope = PrimedScope->ParentScope)
		{
			FUAFAnimNodePrimedInstanceData* DescData = PrimedScope->PrimedInstanceData.FindByPredicate([NodeDesc](const FUAFAnimNodePrimedInstanceData& CandidateData)
			{
				return CandidateData.PrimingDesc == NodeDesc && !CandidateData.bConsumed;
			});
			if (DescData != nullptr)
			{
				// A second creation in the same scope decides on its own
				DescData->bConsumed = true;
				return DescData;
			}
		}
		return nullptr;
	}
}
