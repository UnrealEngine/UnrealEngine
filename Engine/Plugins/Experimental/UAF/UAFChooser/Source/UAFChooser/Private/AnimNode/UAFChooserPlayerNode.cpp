// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNode/UAFChooserPlayerNode.h"
#include "AnimNode/AnimNodeResult.h"
#include "Module/AnimNextModuleInstance.h"
#include "UAF/AnimNodeCore/UAFAnimNodeFactory.h"
#include "UAF/AnimNodeCore/UAFGraphFactoryAssetAnimNodeFactory.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFAssetTraceInfo.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFChooserPlayerNode)

namespace UE::UAF::Chooser
{
FUAFChooserPlayerNode::FUAFChooserPlayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFChooserPlayerNodeDesc& InDesc)
	: FUAFChooserPlayerNodeBase(Context, InDesc)
	, Desc(InDesc)
{
	InitializeAs<FUAFChooserPlayerNode>(Context);
}

void FUAFChooserPlayerNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	// Trace the asset on the node so asset-based nodes consistently surface their "Asset" row in the rewind
	// debugger, and list it in the asset info track.
	UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "Asset", FConstStructView::Make(FUAFAssetTraceInfo(Desc.Chooser)));
	UAF_TRACE_ASSETINFO(Context, GetDebugInstanceId(), Desc.Chooser, Context.GetTotalWeight(), "Asset");

	if (Desc.Chooser)
	{
		FUAFChooserPlayerNodeBase::PreUpdate(Context);
	}
	else
	{
		// Nothing to choose from, but the blend stack must still produce a pose
		FUAFBlendStackNode::PreUpdate(Context);
	}
}

bool FUAFChooserPlayerNode::ChooseNewObject(FUAFAnimGraphUpdateContext& AnimContext, FChooserEvaluationContext& ChooserContext, UObject*& OutResult)
{
	UChooserTable::EvaluateChooser(ChooserContext, Desc.Chooser, FObjectChooserBase::FObjectChooserIteratorCallback::CreateLambda([&OutResult](UObject* InResult)
	{
		OutResult = InResult;
		return FObjectChooserBase::EIteratorStatus::Stop;
	}));
	return true;
}

#if UAF_TRACE_ENABLED
FString FUAFChooserPlayerNode::GetDebugName() const
{
	if (Desc.Chooser)
	{
		return Desc.Chooser->GetName();
	}
	else
	{
		return "Chooser Player";
	}
}

UStruct* FUAFChooserPlayerNode::GetDebugStruct() const
{
	return FUAFChooserPlayerNodeDesc::StaticStruct();
}
#endif

bool FUAFChooserPlayerNode::EvaluateChooser(FUAFAnimGraphUpdateContext& Context, const UUAFAnimChooserTable* Chooser, UObject*& OutChosenObject, FUAFChooserPlayerNodeSettings& OutChosenSettings)
{
	OutChosenObject = nullptr;
	OutChosenSettings = FUAFChooserPlayerNodeSettings();
	if (Chooser == nullptr)
	{
		return false;
	}

	FChooserEvaluationContext ChooserContext;
	ChooserContext.AddStructViewParam(FStructView::Make(*Context.GetVariablesOwner()));
	ChooserContext.AddStructViewParam(FStructView::Make(OutChosenSettings));

	// Add outer object, only for Debugging
	ChooserContext.AddObjectParam(const_cast<UObject*>(Context.GetHostObject()));

	// The first result decides, as in ChooseNewObject, so priming picks the row an update would
	UChooserTable::EvaluateChooser(ChooserContext, Chooser, FObjectChooserBase::FObjectChooserIteratorCallback::CreateLambda([&OutChosenObject](UObject* InResult)
	{
		OutChosenObject = InResult;
		return FObjectChooserBase::EIteratorStatus::Stop;
	}));

	// The inputs ApplySelection accepts. Whether a factory is registered for them is left to the caller,
	// because CreateChildInstance looks the factory up again.
	return OutChosenSettings.AnimNodeData != nullptr || OutChosenSettings.AssetData.IsValid() || OutChosenObject != nullptr;
}

FUAFAnimNodePtr FUAFChooserPlayerNode::CreateInstance(FUAFAnimGraphUpdateContext& Context, const FUAFChooserPlayerNodeDesc& Desc)
{
	const bool bEvaluateOnCreate = Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnCreate;

	// A primed decision replaces the evaluation this instance would otherwise do first
	if (const FUAFChooserPrimedInstanceData* PrimedInstanceData = AnimNodePrimeInstance::ConsumeFromScope<FUAFChooserPrimedInstanceData>(Context, &Desc))
	{
		if (bEvaluateOnCreate)
		{
			if (FUAFAnimNodePtr Instance = CreateChildInstance(Context, PrimedInstanceData->ChosenObject, PrimedInstanceData->ChosenSettings, Desc.MirrorDataTable))
			{
				return Instance;
			}
		}
		else
		{
			// Started here, while the primed instance data is in scope, instead of by the first update
			FUAFAnimNodePtr Instance = MakeAnimNode<FUAFChooserPlayerNode>(Context, Desc);
			FUAFChooserPlayerNode* ChooserNode = static_cast<FUAFChooserPlayerNode*>(Instance.GetReference());
			ChooserNode->ApplySelection(Context, PrimedInstanceData->ChosenObject, PrimedInstanceData->ChosenSettings);
			ChooserNode->bSkipNextChoose = ChooserNode->HasValidChild();
			return Instance;
		}
	}

	if (bEvaluateOnCreate && Desc.Chooser)
	{
		UObject* ChosenObject = nullptr;
		FUAFChooserPlayerNodeSettings ChosenSettings;
		if (EvaluateChooser(Context, Desc.Chooser, ChosenObject, ChosenSettings))
		{
			if (FUAFAnimNodePtr Instance = CreateChildInstance(Context, ChosenObject, ChosenSettings, Desc.MirrorDataTable))
			{
				return Instance;
			}
		}
	}

	return MakeAnimNode<FUAFChooserPlayerNode>(Context, Desc);
}

bool FUAFChooserPlayerNodeDesc::PrimeInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePrimedInstanceData& OutPrimedInstanceData) const
{
	// Evaluated into a local, so Data is filled only when the chooser picked something playable
	FUAFChooserPrimedInstanceData PrimedInstanceData;

	// TODO: Output columns write variables while priming and are not undone when the decision is discarded.
	UObject* ChosenObject = nullptr;
	if (!FUAFChooserPlayerNode::EvaluateChooser(Context, Chooser, ChosenObject, PrimedInstanceData.ChosenSettings))
	{
		return false;
	}

	// Asset data and asset results need a registered factory to become a node, checked in CreateChildInstance's order.
	// Only deciding ahead of time checks it here, so the create paths look the factory up once.
	const FUAFChooserPlayerNodeSettings& ChosenSettings = PrimedInstanceData.ChosenSettings;
	if (ChosenSettings.AnimNodeData == nullptr)
	{
		const bool bHasFactory = ChosenSettings.AssetData.IsValid()
			? FUAFGraphFactoryAssetAnimNodeFactory::IsStructRegistered(const_cast<UScriptStruct*>(ChosenSettings.AssetData.GetScriptStruct()))
			: ChosenObject != nullptr && FUAFAnimNodeFactory::IsAssetRegistered(ChosenObject->GetClass());
		if (!bHasFactory)
		{
			return false;
		}
	}
	PrimedInstanceData.ChosenObject = ChosenObject;
	OutPrimedInstanceData.Data.InitializeAs<FUAFChooserPrimedInstanceData>(MoveTemp(PrimedInstanceData));
	return true;
}

FUAFAnimNodePtr FUAFChooserPlayerNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return FUAFChooserPlayerNode::CreateInstance(Context, *this);
}

EUAFChooserEvaluationFrequency FUAFChooserPlayerNodeDesc::GetResolvedEvaluationFrequency() const
{
	return UUAFAnimChooserTable::ResolveEvaluationFrequency(EvaluationFrequencyMode, Chooser);
}

bool FUAFChooserPlayerNodeDesc::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	return FUAFChooserPlayerBaseDesc::ImportTextItem(*StaticStruct(), Buffer, PortFlags, Parent, ErrorText);
}

void* FUAFChooserPlayerNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack)
{
	if (Id == IUAFAnimNodeDescHasAsset::InterfaceId)
	{
		return static_cast<IUAFAnimNodeDescHasAsset*>(this);
	}
	if (Id == IUAFAnimNodeDescPrimeInstance::InterfaceId)
	{
		return static_cast<IUAFAnimNodeDescPrimeInstance*>(this);
	}
	return nullptr;
}

}
