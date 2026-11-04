// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflinePoseGenerator.h"
#include "AnimGenOfflineMovementSource.h"
#include "AnimGenOfflineGeneratorSection.h"
#include "MovieScene.h"
#include "AnimGenOfflineVersion.h"
#include "Serialization/Archive.h"
#include "UObject/UnrealType.h"

void UAnimGenOfflinePoseGenerator::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(UE::AnimGenOffline::FAnimGenOfflineVersion::GUID);
	Super::Serialize(Ar);
}

#if WITH_EDITOR
void UAnimGenOfflinePoseGenerator::AnalyzeWarnings(const UAnimGenOfflineGeneratorSection& Section, TArray<FAnimGenOfflineGenerationWarning>& OutWarnings) const
{
}

void UAnimGenOfflinePoseGenerator::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.GetPropertyName() == GetMovementSourcePropertyName())
	{
		if (UAnimGenOfflineGeneratorSection* Section = GetTypedOuter<UAnimGenOfflineGeneratorSection>())
		{
			Section->InvalidateChannelProxy();
			Section->SetNeedsRegenerate(true);
			Section->OnPostEditChangeProperty().Broadcast(PropertyChangedEvent);
		}
	}
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (UAnimGenOfflineGeneratorSection* Section = GetTypedOuter<UAnimGenOfflineGeneratorSection>())
	{
		Section->UpdateGenerationWarnings();
	}
}

void UAnimGenOfflinePoseGenerator::PostEditUndo()
{
	if (UAnimGenOfflineGeneratorSection* Section = GetTypedOuter<UAnimGenOfflineGeneratorSection>())
	{
		Section->InvalidateChannelProxy();
	}
	Super::PostEditUndo();
	if (UAnimGenOfflineGeneratorSection* Section = GetTypedOuter<UAnimGenOfflineGeneratorSection>())
	{
		Section->UpdateGenerationWarnings();
	}
}
#endif

void UAnimGenOfflinePoseGenerator::Init()
{
	CreateSequencerTracks();
}

void UAnimGenOfflinePoseGenerator::RegisterChannels(FMovieSceneChannelProxyData& Channels)
{
}

bool UAnimGenOfflinePoseGenerator::GetAnimateInPlace() const
{
	return bAnimateInPlace;
}

const FBox& UAnimGenOfflinePoseGenerator::GetBounds() const
{
	return Bounds;
}

int32 UAnimGenOfflinePoseGenerator::GetPriority() const
{
	return 0;
}

void UAnimGenOfflinePoseGenerator::CreateSequencerTracks()
{
}

void UAnimGenOfflinePoseGenerator::OnAnimationCleared()
{
}

bool UAnimGenOfflinePoseGenerator::GetSupportsFootContacts() const
{
	return true;
}

bool UAnimGenOfflinePoseGenerator::GetSupportsTargetPoses() const
{
	return false;
}

bool UAnimGenOfflinePoseGenerator::GetSupportsQualityLevels() const
{
	return false;
}

FSoftObjectPath UAnimGenOfflinePoseGenerator::GetControlRigAssetPath() const
{
	return FSoftObjectPath();
}

FSoftObjectPath UAnimGenOfflinePoseGenerator::GetGenerationSkeletalMeshPath() const
{
	return FSoftObjectPath();
}

FMovieSceneAudioTriggerChannel* UAnimGenOfflinePoseGenerator::GetTargetPoseChannel()
{
	return nullptr;
}

void UAnimGenOfflinePoseGenerator::GetPoseTargetChannels(TArray<FAnimGenOfflinePoseTargetChannel>& OutChannels)
{
	OutChannels.Reset();
	if (!GetSupportsTargetPoses())
	{
		return;
	}

	OutChannels.Reserve(1 + UE::AnimGenOffline::GetEffectorValues().Num());
	if (FMovieSceneAudioTriggerChannel* Channel = GetTargetPoseChannel())
	{
		OutChannels.Add({UE::AnimGenOffline::GetFullBodyTargetChannelId(), Channel});
	}
	if (GetSupportsEndEffectorTargets())
	{
		for (const EAnimGenOfflineEffector Effector : UE::AnimGenOffline::GetEffectorValues())
		{
			if (FMovieSceneAudioTriggerChannel* Channel = GetEffectorTargetChannel(Effector))
			{
				OutChannels.Add({UE::AnimGenOffline::GetEffectorTargetChannelId(Effector), Channel});
			}
		}
	}
}

FMovieSceneAudioTriggerChannel* UAnimGenOfflinePoseGenerator::GetTargetTransformChannel()
{
	return nullptr;
}

bool UAnimGenOfflinePoseGenerator::GetUsesTargetTransforms() const
{
	return true;
}

bool UAnimGenOfflinePoseGenerator::GetSupportsMovementSource() const
{
	return false;
}

bool UAnimGenOfflinePoseGenerator::CanSelectMovementSource() const
{
	return GetSupportsMovementSource() && GetTypedOuter<UAnimGenOfflineGeneratorSection>() != nullptr;
}

EAnimGenOfflineMovementSource UAnimGenOfflinePoseGenerator::GetMovementSource() const
{
	return MovementSource;
}

void UAnimGenOfflinePoseGenerator::SetMovementSource(EAnimGenOfflineMovementSource NewMovementSource)
{
	if (MovementSource == NewMovementSource)
	{
		return;
	}
	MovementSource = NewMovementSource;
#if WITH_EDITOR
	if (UAnimGenOfflineGeneratorSection* Section = GetTypedOuter<UAnimGenOfflineGeneratorSection>())
	{
		Section->InvalidateChannelProxy();
		Section->SetNeedsRegenerate(true);
		FPropertyChangedEvent PropertyChangedEvent(FindFProperty<FProperty>(StaticClass(), GetMovementSourcePropertyName()));
		Section->OnPostEditChangeProperty().Broadcast(PropertyChangedEvent);
	}
#endif
}

FName UAnimGenOfflinePoseGenerator::GetMovementSourcePropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UAnimGenOfflinePoseGenerator, MovementSource);
}

bool UAnimGenOfflinePoseGenerator::GetSupportsTrajectoryDrivenActor() const
{
	return false;
}

bool UAnimGenOfflinePoseGenerator::GetSupportsEndEffectorTargets() const
{
	return false;
}

FMovieSceneAudioTriggerChannel* UAnimGenOfflinePoseGenerator::GetEffectorTargetChannel(EAnimGenOfflineEffector Effector)
{
	return nullptr;
}

FName UAnimGenOfflinePoseGenerator::GetEffectorBoneName(EAnimGenOfflineEffector Effector) const
{
	return NAME_None;
}

TConstArrayView<FAnimGenOfflineRetargetChainPatch> UAnimGenOfflinePoseGenerator::GetRetargetChainPatches() const
{
	return {};
}

FFrameRate UAnimGenOfflinePoseGenerator::GetModelFrameRate() const
{
	return FFrameRate(30, 1);
}

FVector UAnimGenOfflinePoseGenerator::GetModelFacingAxis() const
{
	return FVector::ForwardVector;
}

void UAnimGenOfflinePoseGenerator::SetBounds(const FBox& NewBounds)
{
	Bounds = NewBounds;
}

UMovieScene* UAnimGenOfflinePoseGenerator::GetMovieScene() const
{
	return GetTypedOuter<UMovieScene>();
}

FGuid UAnimGenOfflinePoseGenerator::GetBindingGuid() const
{
	const UAnimGenOfflineGeneratorSection* Section = GetTypedOuter<UAnimGenOfflineGeneratorSection>();
	if (Section)
	{
		return Section->GetBindingGuid();
	}

	return FGuid();
}

void UAnimGenOfflinePoseGenerator::ApplyControlRigPoseImport(UControlRig& ControlRig, const FReferenceSkeleton& Skeleton,
	TConstArrayView<FTransform> ComponentSpacePose) const
{
}
