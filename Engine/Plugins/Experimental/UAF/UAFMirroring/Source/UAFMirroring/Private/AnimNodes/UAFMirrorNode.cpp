// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNodes/UAFMirrorNode.h"

#include "Animation/MirrorDataTable.h"
#include "Logging/StructuredLog.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

namespace UE::UAF
{
	///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	// FUAFMirrorNodeDesc

	FUAFAnimNodePtr FUAFMirrorNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFMirrorNode>(Context, *this);
	}

	void* FUAFMirrorNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id)
	{
		if (Id == IUAFAnimNodeDescHasAsset::InterfaceId)
		{
			return static_cast<IUAFAnimNodeDescHasAsset*>(this);
		}
		
		return FUAFModifierAnimNodeDesc::GetInterface(Id);
	}

	UObject* FUAFMirrorNodeDesc::GetAsset() const
	{
		return MirrorDataTable; 
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	// FUAFMirrorNode

	FUAFMirrorNode::FUAFMirrorNode(FUAFAnimGraphUpdateContext& GraphContext, const FUAFMirrorNodeDesc& InData)
		: FUAFModifierAnimNode(GraphContext)
		, Data(&InData)
	{
		InitializeAs<FUAFMirrorNode>(GraphContext);
		InitializeModifier(GraphContext, InData);

		if (Data->MirrorDataTable)
		{
			// Setup
			MirrorAnimOp.SetShouldMirror(Data->bShouldMirror.GetValue(GraphContext.GetVariablesOwner()));
			MirrorAnimOp.SetMirrorDataTable(Data->MirrorDataTable);

			// Filtering / Channels
			MirrorAnimOp.SetShouldMirrorBones(Data->bShouldMirrorBones);
			MirrorAnimOp.SetShouldMirrorAttributes(Data->bShouldMirrorAttributes);
			MirrorAnimOp.SetShouldMirrorCurves(Data->bShouldMirrorCurves);

			MirrorAnimOp.SetDebugOwner(this);

			SetPostAnimOp(&MirrorAnimOp);
		}
		else
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

	void FUAFMirrorNode::PreUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		SCOPED_NAMED_EVENT(AnimNode_Mirror_Update, FColor::Cyan);

		UAF_TRACE_ANIMNODE_VALUE(GraphContext, this, "Asset", Data->MirrorDataTable);

		// Channel filters are non-bindable.
		MirrorAnimOp.SetShouldMirror(Data->bShouldMirror.GetValue(GraphContext.GetVariablesOwner()));
		MirrorAnimOp.SetMirrorDataTable(Data->MirrorDataTable);

		FUAFModifierAnimNode::PreUpdate(GraphContext);
	}

	void FUAFMirrorNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFMirrorNode* That = static_cast<FUAFMirrorNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFMirrorAnimOp::StaticStruct(), &That->MirrorAnimOp);
	}

#if UAF_TRACE_ENABLED
	FString FUAFMirrorNode::GetDebugName() const
	{
		static const FString Name = TEXT("Mirror Node");
		
		if (Data->MirrorDataTable)
		{
			return FString::Printf(TEXT("Mirror with %s"), *Data->MirrorDataTable->GetName());
		}
		else
		{
			return Name;
		}
	}

	UStruct* FUAFMirrorNode::GetDebugStruct() const
	{
		return FUAFMirrorNodeDesc::StaticStruct();
	}
#endif
	
} // namespace UE::UAF
