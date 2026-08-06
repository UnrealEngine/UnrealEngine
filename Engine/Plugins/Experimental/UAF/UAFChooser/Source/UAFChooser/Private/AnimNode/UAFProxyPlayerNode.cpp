// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFProxyPlayerNode.h"

#include "ProxyTable.h"
#include "AnimNode/AnimNodeResult.h"

#include "RigUnit_EvaluateChooser.h"
#include "Module/AnimNextModuleInstance.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFProxyPlayerNode)

namespace UE::UAF::Chooser
{
	
FUAFProxyPlayerNode::FUAFProxyPlayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFProxyPlayerNodeDesc& InDesc)
	: FUAFChooserPlayerNodeBase(Context, InDesc)
	, Desc(InDesc)
{
	InitializeAs<FUAFProxyPlayerNode>(Context);
}

void FUAFProxyPlayerNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "Asset", Desc.ProxyAsset);

	if (Desc.ProxyAsset)
	{
		FUAFChooserPlayerNodeBase::PreUpdate(Context);
	}
}

bool FUAFProxyPlayerNode::ChooseNewObject(FUAFAnimGraphUpdateContext& AnimContext, FChooserEvaluationContext& ChooserContext, UObject*& OutResult)
{
	if (UProxyTable* Table = Cast<UProxyTable>(Desc.ProxyTable.GetValue(AnimContext.GetVariablesOwner())))
	{
		OutResult = Table->FindProxyObject(Desc.ProxyAsset->Guid, ChooserContext);
		return true;
	}
	return false;
}
	
#if UAF_TRACE_ENABLED
FString FUAFProxyPlayerNode::GetDebugName() const
{
	if (Desc.ProxyAsset)
	{
		return Desc.ProxyAsset->GetName();
	}
	else
	{
		return "Proxy Player";
	}
}

UStruct* FUAFProxyPlayerNode::GetDebugStruct() const
{
	return FUAFProxyPlayerNodeDesc::StaticStruct();
}
#endif
	
FUAFAnimNodePtr FUAFProxyPlayerNode::EvaluateProxy(FUAFAnimGraphUpdateContext& Context, const FUAFProxyPlayerNodeDesc& Desc)
{
	if (Desc.ProxyAsset)
	{
		FChooserEvaluationContext ChooserContext;
		ChooserContext.AddStructViewParam(FStructView::Make(*Context.GetVariablesOwner()));

		FUAFChooserPlayerNodeSettings Settings;
		ChooserContext.AddStructViewParam(FStructView::Make(Settings));

		// Add outer object, only for Debugging
		ChooserContext.AddObjectParam(const_cast<UObject*>(Context.GetHostObject()));

		if (UProxyTable* Table = Cast<UProxyTable>(Desc.ProxyTable.GetValue(Context.GetVariablesOwner())))
		{
			UObject* Result = Table->FindProxyObject(Desc.ProxyAsset->Guid, ChooserContext);
			return CreateChildInstance(Context, Result, Settings, Desc.MirrorDataTable);
		}
	}

	return nullptr;
}

FUAFAnimNodePtr FUAFProxyPlayerNode::CreateInstance(FUAFAnimGraphUpdateContext& Context, const FUAFProxyPlayerNodeDesc& Desc)
{
	if (Desc.EvaluationFrequency == EChooserEvaluationFrequency::OnInitialUpdate || Desc.EvaluationFrequency == EChooserEvaluationFrequency::OnBecomeRelevant )
	{
		// evaluate immediately
		if (Desc.ProxyAsset)
		{
			if (FUAFAnimNodePtr Instance = EvaluateProxy(Context, Desc))
			{
				return Instance;
			}
		}
	}

	return MakeAnimNode<FUAFProxyPlayerNode>(Context, Desc);
}

FUAFAnimNodePtr FUAFProxyPlayerNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return FUAFProxyPlayerNode::CreateInstance(Context, *this);

}

void* FUAFProxyPlayerNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id)
{
	if (Id == IUAFAnimNodeDescHasAsset::InterfaceId)
	{
		return static_cast<IUAFAnimNodeDescHasAsset*>(this);
	}
	return nullptr;
}

}
