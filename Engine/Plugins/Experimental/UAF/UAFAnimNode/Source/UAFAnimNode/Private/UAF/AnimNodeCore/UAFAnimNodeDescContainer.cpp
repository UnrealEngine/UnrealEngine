// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNodeDescContainer.h"

#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"

namespace UE::UAF
{
	FUAFAnimNodeDescContainer::FUAFAnimNodeDescContainer(FUAFAnimGraphUpdateContext& Context, FInstancedStruct&& InDesc)
		: FUAFModifierAnimNode(Context)
		, Desc(MoveTemp(InDesc))
	{
		InitializeAs<FUAFAnimNodeDescContainer>(Context);

		// Made from our own desc, which lives as long as we do
		const FUAFAnimNodeDesc* NodeDesc = Desc.GetPtr<FUAFAnimNodeDesc>();
		ensureMsgf(NodeDesc != nullptr, TEXT("A desc container received no anim node desc. It holds the null pose instead."));
		InitializeModifier(Context, NodeDesc != nullptr ? NodeDesc->CreateInstance(Context) : FUAFAnimNodePtr());
	}

	void FUAFAnimNodeDescContainer::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		static_cast<FUAFAnimNodeDescContainer*>(This)->Desc.AddStructReferencedObjects(Collector);
		FUAFModifierAnimNode::AddReferencedObjects(This, Collector);
	}

#if UAF_TRACE_ENABLED
	FString FUAFAnimNodeDescContainer::GetDebugName() const
	{
		return FString::Printf(TEXT("Desc Container (%ls)"), *GetNameSafe(Desc.GetScriptStruct()));
	}
#endif
}
