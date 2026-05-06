// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFSequencePlayer.h"

#include "AnimationRuntime.h"
#include "Module/AnimNextModuleInstance.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"
#include "UAFLogging.h"
#include "UAF/Synchronization/UAFSynchronizationData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSequencePlayer)

namespace UE::UAF
{
	// Return if the sequence player should loop, based on the setting on the Sequence itself, and the LoopMode enum
	bool ShouldLoopSequence(const UAnimSequence* Sequence, EAnimAssetLoopMode LoopMode)
	{
		switch (LoopMode)
		{
		case EAnimAssetLoopMode::Auto:
			return Sequence ? Sequence->bLoop : false;
		case EAnimAssetLoopMode::ForceLoop:
			return true;
		case EAnimAssetLoopMode::ForceNonLoop:
			return false;
		default:
			return false;
		}
	}
	
	FUAFSequencePlayer::FUAFSequencePlayer(FUAFAnimGraphUpdateContext& Context, const FUAFSequencePlayerData* InData)
		: FUAFAnimNode(Context)
	{
		InitializeAs<FUAFSequencePlayer>(Context);
	
		if (InData->Sequence)
		{
			const bool bIsLooping = ShouldLoopSequence(InData->Sequence, InData->LoopMode);

			constexpr bool bInterpolate = true;
			constexpr bool bExtractTrajectory = true;
			DecompressAnimOp.Initialize(InData->Sequence, InData->StartTime, bIsLooping, bInterpolate, bExtractTrajectory);
			DecompressAnimOp.SetDebugOwner(this);
			
			SyncData = InData->Sequence->FindMetaDataByClass<UUAFSynchronizationData>();
			if (SyncData)
			{
				if (SyncData->PhaseTracks.Num() == 0)
				{
					SyncData = nullptr;
				}
			}

			SetPostAnimOp(&DecompressAnimOp);
		}
		else
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

	FUAFSequencePlayer::FUAFSequencePlayer(FUAFAnimGraphUpdateContext& Context, const UAnimSequence* InSequence, EAnimAssetLoopMode InLoopMode)
		: FUAFAnimNode(Context)
	{
		InitializeAs<FUAFSequencePlayer>(Context);
	
		if (InSequence)
		{
			const bool bIsLooping = ShouldLoopSequence(InSequence, InLoopMode);

			constexpr bool bInterpolate = true;
			constexpr bool bExtractTrajectory = true;
			DecompressAnimOp.Initialize(InSequence, 0.0f, bIsLooping, bInterpolate, bExtractTrajectory);
			DecompressAnimOp.SetDebugOwner(this);
			
			SyncData = InSequence->FindMetaDataByClass<UUAFSynchronizationData>();
			if (SyncData)
			{
				if (SyncData->PhaseTracks.Num() == 0)
				{
					SyncData = nullptr;
				}
			}

			SetPostAnimOp(&DecompressAnimOp);
		}
		else
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

	void FUAFSequencePlayer::PreUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		SCOPED_NAMED_EVENT(AnimNode_Update_SequenceController, FColor::Green);

		UAF_TRACE_ANIMNODE_VALUE(GraphContext, this, "Asset", DecompressAnimOp.GetAnimSequence());

		float DeltaTime;
		float TargetPhase;
		if (GraphContext.GetTargetPhase(TargetPhase))
		{
			if (SyncData)
			{
				const FUAFPhaseTrack& SyncTrack = SyncData->PhaseTracks[0]; // todo: select phase track based on something from the context
				
				float Time = SyncTrack.FindNextTimeForPhase(TargetPhase, SyncCache);
				
				if (Time < DecompressAnimOp.GetCurrentTime())
				{
					// assume we looped (todo: output loop state from FindNextTimeForPhase, and handle negative playback rate)
					Time = Time + DecompressAnimOp.GetDuration();
				}
				
				DeltaTime = Time - DecompressAnimOp.GetCurrentTime();
			
				DecompressAnimOp.AdvanceTime(DeltaTime);
				
				CurrentPhase = TargetPhase; // todo: this should be output from FindNextTimeForPhase, so it's actually in the phase range of the sequence
			}
			else
			{
				// Sync to target Phase for animations with no sync markers
				TargetPhase = FMath::Fractional(TargetPhase);
				float TickToPhase = TargetPhase;
				if (TickToPhase - CurrentPhase < 0)
				{
					// todo: support negative playback rates correctly
					TickToPhase += 1.0f;
				}
		
				DeltaTime = (TickToPhase * DecompressAnimOp.GetDuration()) - DecompressAnimOp.GetCurrentTime();
			
				DecompressAnimOp.AdvanceTime(DeltaTime);
				
				CurrentPhase = TargetPhase;
			}
			
		}
		else
		{
			DeltaTime = GraphContext.GetDeltaTime();
			DecompressAnimOp.AdvanceTime(DeltaTime);
			
			if (SyncData)
			{
				const FUAFPhaseTrack& SyncTrack = SyncData->PhaseTracks[0]; // todo: select phase track based on something from the context
				CurrentPhase = SyncTrack.FindPhaseForTime(DecompressAnimOp.GetCurrentTime(), SyncCache);
			}
			else
			{
				// Phase computation for animations with no sync markers
				CurrentPhase =  (DecompressAnimOp.GetDuration() < UE_SMALL_NUMBER) ? 0 : DecompressAnimOp.GetCurrentTime() / DecompressAnimOp.GetDuration();
			}
		}
		
		UAF_TRACE_ANIMNODE_VALUE(GraphContext, this, "DeltaTime", DeltaTime);
	}

	void* FUAFSequencePlayer::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		if (Id == IUAFAnimNodeTimeline::InterfaceId)
		{
			return static_cast<IUAFAnimNodeTimeline*>(this);
		}

		if (Id == IUAFRootMotionProvider::InterfaceId)
		{
			return static_cast<IUAFRootMotionProvider*>(this);
		}

		return nullptr;
	}

	void FUAFSequencePlayer::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFSequencePlayer* That = static_cast<FUAFSequencePlayer*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFDecompressAnimSequenceAnimOp::StaticStruct(), &That->DecompressAnimOp);
	}

#if UAF_TRACE_ENABLED
	FString FUAFSequencePlayer::GetDebugName() const
	{
		if (const UAnimSequence* Sequence = DecompressAnimOp.GetAnimSequence())
		{
			return Sequence->GetName();
		}
		else
		{
			return "Sequence Player";
		}
	}

	UStruct* FUAFSequencePlayer::GetDebugStruct() const
	{
		return FUAFSequencePlayerData::StaticStruct();
	}
#endif
	
	void FUAFSequencePlayer::GetTimelineState(FUAFAnimNodeTimelineState& OutTimelineState) const
	{
		OutTimelineState.CurrentTime = DecompressAnimOp.GetCurrentTime();
		OutTimelineState.Duration = DecompressAnimOp.GetDuration();
		OutTimelineState.bIsLooping = DecompressAnimOp.IsLooping();
		OutTimelineState.bHasLooped = DecompressAnimOp.GetTimeAdvanceResult() == ETAA_Looped;
		OutTimelineState.bHasFinished = DecompressAnimOp.GetTimeAdvanceResult() == ETAA_Finished;
		
		OutTimelineState.CurrentPhase = CurrentPhase;
		OutTimelineState.PhaseVelocity = PhaseVelocity;
	}
	
	float FUAFSequencePlayer::ComputePhaseVelocity(float DeltaTime)
	{
		if (SyncData)
		{
			const FUAFPhaseTrack& SyncTrack = SyncData->PhaseTracks[0]; // todo: select phase track based on something from the context
			PhaseVelocity = SyncTrack.GetPhaseVelocity(DecompressAnimOp.GetCurrentTime(), DeltaTime, SyncCache);
		}
		else
		{
			// PhaseVelocity Computation for animations without sync markers
			PhaseVelocity =  (DecompressAnimOp.GetDuration() < UE_SMALL_NUMBER) ? 0 : 1.0f / DecompressAnimOp.GetDuration();
		}
		
		return PhaseVelocity;
	}

	void FUAFSequencePlayer::SetTimelineInitParams(const FUAFAnimNodeTimelineInitParams& InitParams)
	{
		if (InitParams.Type == EUAFAnimNodeTimelineInitType::Time)
		{
			DecompressAnimOp.SetCurrentTime(InitParams.Offset);
			
			if (SyncData)
			{
				const FUAFPhaseTrack& SyncTrack = SyncData->PhaseTracks[0]; // todo: select phase track based on something from the context
				CurrentPhase = SyncTrack.FindPhaseForTime(DecompressAnimOp.GetCurrentTime(), SyncCache);
			}
			else
			{
				// Phase computation for animations with no sync markers
				CurrentPhase =  (DecompressAnimOp.GetDuration() < UE_SMALL_NUMBER) ? 0 : DecompressAnimOp.GetCurrentTime() / DecompressAnimOp.GetDuration();
			}
		}
		else if (InitParams.Type == EUAFAnimNodeTimelineInitType::Phase)
		{
			if (SyncData)
			{
				const FUAFPhaseTrack& SyncTrack = SyncData->PhaseTracks[0]; // todo: select phase track based on something from the context
				float StartTime = SyncTrack.FindNextTimeForPhase(InitParams.Offset, SyncCache);
				CurrentPhase = InitParams.Offset;
				DecompressAnimOp.SetCurrentTime(StartTime);
			}
			else
			{
				// Phase Initialization for animations with no sync markers
				DecompressAnimOp.SetCurrentTime(InitParams.Offset * DecompressAnimOp.GetDuration());
				CurrentPhase = InitParams.Offset;
			}
		}
	}

	FTransform FUAFSequencePlayer::ExtractRootMotion(float StartTime, float DeltaTime, bool bAllowLooping) const
	{
		if (const UAnimSequence* AnimSequence = DecompressAnimOp.GetAnimSequence())
		{
			// We do not check for lifetimes, assume the sequence is alive during pose list execution.
			check(AnimSequence->IsValidLowLevel());

			const bool bIsLooping = DecompressAnimOp.IsLooping();

			// Make sure we don't extract outside our valid range
			StartTime = FMath::Clamp(StartTime, 0.0f, AnimSequence->GetPlayLength());

			return AnimSequence->ExtractRootMotion(FAnimExtractContext(static_cast<double>(StartTime), true, FDeltaTimeRecord(DeltaTime), bAllowLooping && bIsLooping));
		}

		return FTransform::Identity;
	}
	FUAFAnimNodePtr FUAFSequencePlayerData::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFSequencePlayer>(Context, this);
	}

	void* FUAFSequencePlayerData::GetInterface(FUAFAnimNodeDataInterfaceId Id)
	{
		if (Id == IUAFAnimNodeDataHasAsset::InterfaceId)
		{
			return static_cast<IUAFAnimNodeDataHasAsset*>(this);
		}

		return nullptr;
	}	
}
