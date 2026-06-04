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

	FUAFMirrorNode::FUAFMirrorNode(FUAFAnimGraphUpdateContext& Context, const FUAFMirrorNodeDesc& InData)
		: FUAFModifierAnimNode(Context)
		, Data(&InData)
	{
		InitializeAs<FUAFMirrorNode>(Context);
		InitializeModifier(Context, InData);

		if (Data->MirrorDataTable)
		{
			// Setup
			MirrorAnimOp.SetShouldMirror(Data->bShouldMirror.GetValue(Context.GetVariablesOwner()));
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
	
	void* FUAFMirrorNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		// only return this for IUAFAnimNodeTimeline, if we are mirroring phase, and our child implements that interface
		if (Data->bShouldMirrorPhase && Id == IUAFAnimNodeTimeline::InterfaceId)
		{
			if (FUAFAnimNode* Child = GetChild())
			{
				if (Child->FindInterface<IUAFAnimNodeTimeline>())
				{
					return static_cast<IUAFAnimNodeTimeline*>(this);
				}
			}
		}
		
		return FUAFModifierAnimNode::GetInterface(Id, VisitorStack);
	}
	
	void FUAFMirrorNode::GetTimelineState(FUAFAnimNodeTimelineState& OutTimelineState) const
	{
		OutTimelineState = TimelineState;
	}

	FPhaseValue FUAFMirrorNode::ComputePhaseVelocity(float DeltaTime)
	{
		if (FUAFAnimNode* Child = GetChild())
		{
			if (IUAFAnimNodeTimeline* ChildTimeline = Child->FindInterface<IUAFAnimNodeTimeline>())
			{
				// just pass through to child
				return ChildTimeline->ComputePhaseVelocity(DeltaTime);
			}
		}
		
		return FPhaseValue();
	}	
	
	void FUAFMirrorNode::SetTimelineInitParams(const FUAFAnimNodeTimelineInitParams& InitParams)
	{
		if (FUAFAnimNode* Child = GetChild())
		{
			if (IUAFAnimNodeTimeline* ChildTimeline = Child->FindInterface<IUAFAnimNodeTimeline>())
			{
				if (MirrorAnimOp.GetShouldMirror() == false || InitParams.Type == EUAFAnimNodeTimelineInitType::Time)
				{
					ChildTimeline->SetTimelineInitParams(InitParams);
				}
				else
				{
					FUAFAnimNodeTimelineInitParams MirroredInitParams = { EUAFAnimNodeTimelineInitType::Phase, InitParams.Offset + Data->MirroredPhaseOffset };
					ChildTimeline->SetTimelineInitParams(MirroredInitParams);
				}
			}			
		}
	}
	
	
	void FUAFMirrorNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		SCOPED_NAMED_EVENT(AnimNode_Mirror_Update, FColor::Cyan);

		UAF_TRACE_ANIMNODE_VALUE(Context, this, "Asset", Data->MirrorDataTable);

		// Channel filters are non-bindable.
		MirrorAnimOp.SetShouldMirror(Data->bShouldMirror.GetValue(Context.GetVariablesOwner()));
		MirrorAnimOp.SetMirrorDataTable(Data->MirrorDataTable);
		
		
		if (Data->bShouldMirrorPhase && MirrorAnimOp.GetShouldMirror())
		{
			float TargetPhase;
			if (Context.GetTargetPhase(TargetPhase))
			{
				RestoreTargetPhase = TargetPhase;
				Context.ClearTargetPhase();
				Context.SetTargetPhase(TargetPhase + Data->MirroredPhaseOffset);
				bSetTargetPhase = true;
			}
		}
	}

	void FUAFMirrorNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		if (bSetTargetPhase)
		{
			bSetTargetPhase = false;
			Context.ClearTargetPhase();
			Context.SetTargetPhase(RestoreTargetPhase);
		}
		
		if (FUAFAnimNode* Child = GetChild())
		{
			if (IUAFAnimNodeTimeline* ChildTimeline = Child->FindInterface<IUAFAnimNodeTimeline>())
			{
				ChildTimeline->GetTimelineState(TimelineState);
				
				if (Data->bShouldMirrorPhase && MirrorAnimOp.GetShouldMirror())
				{
					if (TimelineState.CurrentPhase.IsValid())
					{
						float OffsetPhase = TimelineState.CurrentPhase.GetValue() - Data->MirroredPhaseOffset;
						
						if (OffsetPhase < 0.0f)
						{
							OffsetPhase ++;
						}
						TimelineState.CurrentPhase.SetValue(OffsetPhase);
					}
				}
			}
				
		}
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
