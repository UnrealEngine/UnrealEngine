// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ContextualAnimTypes.h"
#include "AnimationUtils.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "AnimNotifyState_MotionWarping.h"
#include "ContextualAnimUtilities.h"
#include "RootMotionModifier.h"
#include "ContextualAnimSelectionCriterion.h"
#include "ContextualAnimSceneActorComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "MotionWarpingComponent.h"
#include "Algo/RandomShuffle.h"
#include "ContextualAnimOverrideInterface.h"
#include "VisualLogger/VisualLogger.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ContextualAnimTypes)

DEFINE_LOG_CATEGORY(LogContextualAnim);

const FContextualAnimSceneBinding FContextualAnimSceneBinding::InvalidBinding;

void FContextualAnimSceneBinding::SetOverrideData(const FContextualAnimationOverrideData& InData)
{
	SoftAnimation = InData.GetEffectiveSoftAnimation();
	MeshToScene = InData.MeshToScene;

	AlignmentData = InData.AlignmentData;
	IKTargetData = InData.IKTargetData;

	// The override may have changed the animation, so the cached alignment/IK target tracks need to be regenerated at runtime.
	bAlignmentRegenPending = true;
	bIKTargetsRegenPending = true;
}

UAnimSequenceBase* FContextualAnimSceneBinding::GetAnimation_Ensured() const
{
	// Return animation if already loaded, ensure otherwise
	if (!SoftAnimation.IsNull())
	{
		if (UAnimSequenceBase* Anim = SoftAnimation.Get())
		{
			return Anim;
		}

		ensureMsgf(false, TEXT("FContextualAnimSceneBinding::GetAnimation_Ensured. Expected '%s' to be loaded"), *SoftAnimation.ToString());
	}

	return nullptr;
}

const FContextualAnimTrack FContextualAnimTrack::EmptyTrack;
const FContextualAnimIKTarget FContextualAnimIKTarget::InvalidIKTarget;
const FContextualAnimIKTargetDefContainer FContextualAnimIKTargetDefContainer::EmptyContainer;
const FContextualAnimRoleDefinition FContextualAnimRoleDefinition::InvalidRoleDefinition;

// FContextualAnimAlignmentTrackContainer
///////////////////////////////////////////////////////////////////////

FTransform FContextualAnimAlignmentTrackContainer::ExtractTransformAtTime(const FName& TrackName, float Time) const
{
	const int32 TrackIndex = Tracks.TrackNames.IndexOfByKey(TrackName);
	return ExtractTransformAtTime(TrackIndex, Time);
}

FTransform FContextualAnimAlignmentTrackContainer::ExtractTransformAtTime(int32 TrackIndex, float Time) const
{
	FTransform AlignmentTransform = FTransform::Identity;

	if (Tracks.AnimationTracks.IsValidIndex(TrackIndex))
	{
		const FRawAnimSequenceTrack& Track = Tracks.AnimationTracks[TrackIndex];
		const int32 TotalFrames = Track.PosKeys.Num();
		const float TrackLength = (TotalFrames - 1) * SampleInterval;
		FAnimationUtils::ExtractTransformFromTrack(Track, Time, TotalFrames, TrackLength, EAnimInterpolationType::Linear, AlignmentTransform);
	}

	return AlignmentTransform;
}

float FContextualAnimTrack::GetSyncTimeForWarpSection(int32 WarpSectionIndex) const
{
	float StartTime, EndTime;
	GetStartAndEndTimeForWarpSection(WarpSectionIndex, StartTime, EndTime);
	return EndTime;
}

float FContextualAnimTrack::GetSyncTimeForWarpSection(const FName& WarpSectionName) const
{
	float StartTime, EndTime;
	GetStartAndEndTimeForWarpSection(WarpSectionName, StartTime, EndTime);
	return EndTime;
}

void FContextualAnimTrack::GetStartAndEndTimeForWarpSection(int32 WarpSectionIndex, float& OutStartTime, float& OutEndTime) const
{
	//@TODO: We need a better way to identify warping sections withing the animation. This is just a temp solution
	//@TODO: We should cache this data

	OutStartTime = 0.f;
	OutEndTime = 0.f;

	const UAnimSequenceBase* Anim = GetAnimation_Ensured();
	if (Anim && WarpSectionIndex >= 0)
	{
		FName LastWarpTargetName = NAME_None;
		int32 LastWarpSectionIndex = INDEX_NONE;

		for (int32 Idx = 0; Idx < Anim->Notifies.Num(); Idx++)
		{
			const FAnimNotifyEvent& NotifyEvent = Anim->Notifies[Idx];
			if (const UAnimNotifyState_MotionWarping* Notify = Cast<const UAnimNotifyState_MotionWarping>(NotifyEvent.NotifyStateClass))
			{
				if (const URootMotionModifier_Warp* Modifier = Cast<const URootMotionModifier_Warp>(Notify->RootMotionModifier))
				{
					const FName WarpTargetName = Modifier->WarpTargetName;
					if (WarpTargetName != NAME_None)
					{
						// First valid warping window. Initialize everything
						if (LastWarpSectionIndex == INDEX_NONE)
						{
							LastWarpTargetName = WarpTargetName;
							OutStartTime = NotifyEvent.GetTriggerTime();
							OutEndTime = NotifyEvent.GetEndTriggerTime();
							LastWarpSectionIndex = 0;
						}
						// If we hit another warping window but the sync point is the same as the previous, update SyncTime.
						// This is to deal with cases where a first short window is used to face the alignment point and a second one to perform the rest of the warp
						else if (WarpTargetName == LastWarpTargetName)
						{
							OutStartTime = NotifyEvent.GetTriggerTime();
							OutEndTime = NotifyEvent.GetEndTriggerTime();
						}
						// If we hit another warping window but with a different sync point name means that we have hit the first window of another warping section
						else
						{
							// If we haven't reached the desired WarpSection yet. Update control vars and keep moving
							if (WarpSectionIndex > LastWarpSectionIndex)
							{
								LastWarpTargetName = WarpTargetName;
								OutStartTime = NotifyEvent.GetTriggerTime();
								OutEndTime = NotifyEvent.GetEndTriggerTime();
								LastWarpSectionIndex++;
							}
							// Otherwise, stop here and return the value of the last window we found
							else
							{
								break;
							}
						}
					}
				}
			}
		}
	}
}

void FContextualAnimTrack::GetStartAndEndTimeForWarpSection(const FName& WarpSectionName, float& OutStartTime, float& OutEndTime) const
{
	//@TODO: We need a better way to identify warping sections within the animation. This is just a temp solution
	//@TODO: We should cache this data

	OutStartTime = 0.f;
	OutEndTime = 0.f;

	int32 Index = INDEX_NONE;
	float LastEndTime = 0.f;
	const UAnimSequenceBase* Anim = GetAnimation_Ensured();
	if (Anim && WarpSectionName != NAME_None)
	{
		for (int32 Idx = 0; Idx < Anim->Notifies.Num(); Idx++)
		{
			const FAnimNotifyEvent& NotifyEvent = Anim->Notifies[Idx];
			if (const UAnimNotifyState_MotionWarping* Notify = Cast<const UAnimNotifyState_MotionWarping>(NotifyEvent.NotifyStateClass))
			{
				if (const URootMotionModifier_Warp* Config = Cast<const URootMotionModifier_Warp>(Notify->RootMotionModifier))
				{
					const FName WarpTargetName = Config->WarpTargetName;
					if (WarpSectionName == WarpTargetName)
					{
						const float NotifyEndTriggerTime = NotifyEvent.GetEndTriggerTime();
						if(NotifyEndTriggerTime > LastEndTime)
						{
							LastEndTime = NotifyEndTriggerTime;
							Index = Idx;
						}
					}
				}
			}
		}
	}

	if(Index != INDEX_NONE)
	{
		const FAnimNotifyEvent& NotifyEvent = Anim->Notifies[Index];
		OutStartTime = NotifyEvent.GetTriggerTime();
		OutEndTime = NotifyEvent.GetEndTriggerTime();
	}
}

bool FContextualAnimTrack::DoesQuerierPassSelectionCriteria(const FContextualAnimSceneBindingContext& Primary, const FContextualAnimSceneBindingContext& Querier) const
{
	for (const UContextualAnimSelectionCriterion* Criterion : SelectionCriteria)
	{
		if (Criterion && !Criterion->DoesQuerierPassCondition(Primary, Querier))
		{
			UE_LOGF(LogContextualAnim, Verbose, "\t\t\t '%ls' condition check failed.", *GetNameSafe(Criterion));
			return false;
		}
		else
		{
			UE_LOGF(LogContextualAnim, Verbose, "\t\t\t '%ls' condition check passed.", *GetNameSafe(Criterion));
		}
	}

	return true;
}

FTransform FContextualAnimTrack::GetRootTransformAtTime(float Time) const
{
	FTransform RootTransform = FTransform::Identity;
	if (UAnimSequenceBase* Anim = GetAnimation_Ensured())
	{
		RootTransform = UContextualAnimUtilities::ExtractRootTransformFromAnimation(Anim, Time);
	}

	return RootTransform * MeshToScene;
}

UAnimSequenceBase* FContextualAnimTrack::GetAnimation_Ensured() const
{
	// Prefer the hard reference (loaded with the asset)
	if (Animation)
	{
		return Animation;
	}

	// Return soft animation if already loaded, ensure otherwise
	if (!SoftAnimation.IsNull())
	{
		if (UAnimSequenceBase* Anim = SoftAnimation.Get())
		{
			return Anim;
		}

		ensureMsgf(false, TEXT("FContextualAnimTrack::GetAnimation_Ensured. Expected '%s' to be loaded"), *SoftAnimation.ToString());
	}

	return nullptr;
}

// FContextualAnimSceneBindingContext
///////////////////////////////////////////////////////////////////////

void FContextualAnimSceneBindingContext::SetExternalTransform(const FTransform& InTransform)
{
	ExternalTransform = InTransform;
}

void FContextualAnimSceneBindingContext::AddGameplayTag(const FGameplayTag& Tag)
{
	ExternalGameplayTags.AddTag(Tag);
}

bool FContextualAnimSceneBindingContext::HasMatchingGameplayTag(const FGameplayTag& TagToCheck) const
{
	return ExternalGameplayTags.HasTag(TagToCheck);
}

bool FContextualAnimSceneBindingContext::HasAllMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const
{
	return ExternalGameplayTags.HasAll(TagContainer);
}

bool FContextualAnimSceneBindingContext::HasAnyMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const
{
	return ExternalGameplayTags.HasAny(TagContainer);
}

FTransform FContextualAnimSceneBindingContext::GetTransform() const
{
	// If created with an external transform, used that one to represent the location/rotation of the actor
	if (ExternalTransform.IsSet())
	{
		return ExternalTransform.GetValue();
	}
	else if (UContextualAnimSceneActorComponent* Comp = GetSceneActorComponent())
	{
		if (AActor* OwnerActor = Comp->GetOwner())
		{
			return Comp->AlignmentOffset * OwnerActor->GetActorTransform();
		}
	}

	return FTransform::Identity;
}

FVector FContextualAnimSceneBindingContext::GetVelocity() const
{
	if (ExternalVelocity.IsSet())
	{
		return ExternalVelocity.GetValue();
	}
	else if (AActor* ActorPtr = GetActor())
	{
		return ActorPtr->GetVelocity();
	}

	return FVector::ZeroVector;
}

UContextualAnimSceneActorComponent* FContextualAnimSceneBindingContext::GetSceneActorComponent() const
{
	if (!CachedSceneActorComp.IsValid() || CachedSceneActorComp->GetOwner() != GetActor())
	{
		if (Actor.IsValid())
		{
			CachedSceneActorComp = Actor->FindComponentByClass<UContextualAnimSceneActorComponent>();
		}
	}

	return CachedSceneActorComp.Get();
}

UAnimInstance* FContextualAnimSceneBindingContext::GetAnimInstance() const
{
	if (!CachedAnimInstance.IsValid() || CachedAnimInstance->GetOwningActor() != GetActor())
	{
		CachedAnimInstance = UContextualAnimUtilities::TryGetAnimInstance(GetActor());
	}

	return CachedAnimInstance.Get();
}

USkeletalMeshComponent* FContextualAnimSceneBindingContext::GetSkeletalMeshComponent() const
{
	if (!CachedSkeletalMesh.IsValid() || CachedSkeletalMesh->GetOwner() != GetActor())
	{
		CachedSkeletalMesh = UContextualAnimUtilities::TryGetSkeletalMeshComponent(GetActor());
	}

	return CachedSkeletalMesh.Get();
}

UCharacterMovementComponent* FContextualAnimSceneBindingContext::GetCharacterMovementComponent() const
{
	if (!CachedMovementComp.IsValid() || CachedMovementComp->GetOwner() != GetActor())
	{
		if (Actor.IsValid())
		{
			CachedMovementComp = Actor->FindComponentByClass<UCharacterMovementComponent>();
		}
	}

	return CachedMovementComp.Get();
}

UMotionWarpingComponent* FContextualAnimSceneBindingContext::GetMotionWarpingComponent() const
{
	if (!CachedMotionWarpingComp.IsValid() || CachedMotionWarpingComp->GetOwner() != GetActor())
	{
		if (Actor.IsValid())
		{
			CachedMotionWarpingComp = Actor->FindComponentByClass<UMotionWarpingComponent>();
		}
	}

	return CachedMotionWarpingComp.Get();
}

// FContextualAnimSceneBinding
///////////////////////////////////////////////////////////////////////

FContextualAnimSceneBinding::FContextualAnimSceneBinding(const FContextualAnimSceneBindingContext& InContext, const FContextualAnimTrack& InAnimTrack)
{
	Context = InContext;
	SetAnimTrack(InAnimTrack);
}

FTransform FContextualAnimSceneBinding::GetIKTargetTransform(const FName& TrackName, float Time) const
{
	return IKTargetData.ExtractTransformAtTime(TrackName, Time);
}

FTransform FContextualAnimSceneBinding::GetAlignmentTransform(const FName& TrackName, float Time) const
{
	return AlignmentData.ExtractTransformAtTime(TrackName, Time);
}

void FContextualAnimSceneBinding::SetAnimTrack(const FContextualAnimTrack& InAnimTrack)
{
	SectionIdx = InAnimTrack.SectionIdx;
	AnimSetIdx = InAnimTrack.AnimSetIdx;
	AnimTrackIdx = InAnimTrack.AnimTrackIdx;
	SoftAnimation = InAnimTrack.Animation ? TSoftObjectPtr<UAnimSequenceBase>(InAnimTrack.Animation.Get()) : InAnimTrack.SoftAnimation;
	AlignmentData = InAnimTrack.AlignmentData;
	IKTargetData = InAnimTrack.IKTargetData;
	MeshToScene = InAnimTrack.MeshToScene;
}

FAnimMontageInstance* FContextualAnimSceneBinding::GetAnimMontageInstance() const
{
	if (UAnimInstance* AnimInstance = GetAnimInstance())
	{
		return AnimInstance->GetActiveMontageInstance();
	}

	return nullptr;
}

float FContextualAnimSceneBinding::GetAnimMontageTime() const
{
	const FAnimMontageInstance* MontageInstance = GetAnimMontageInstance();
	return MontageInstance ? MontageInstance->GetPosition() : -1.f;
}

FName FContextualAnimSceneBinding::GetCurrentSection() const
{
	const FAnimMontageInstance* MontageInstance = GetAnimMontageInstance();
	return MontageInstance ? MontageInstance->GetCurrentSection() : NAME_None;
}

int32 FContextualAnimSceneBinding::GetCurrentSectionIndex() const
{
	if (const FAnimMontageInstance* MontageInstance = GetAnimMontageInstance())
	{
		float CurrentPosition;
		return MontageInstance->Montage->GetAnimCompositeSectionIndexFromPos(MontageInstance->GetPosition(), CurrentPosition);
	}

	return INDEX_NONE;
}

// FContextualAnimSceneBindings
///////////////////////////////////////////////////////////////////////

FContextualAnimSceneBindings::FContextualAnimSceneBindings(const UContextualAnimSceneAsset& InSceneAsset, int32 InSectionIdx, int32 InAnimSetIdx)
{
	if (ensureAlways(InSceneAsset.HasValidData()))
	{
		SceneAsset = &InSceneAsset;
		SectionIdx_DEPRECATED = InSectionIdx;
		AnimSetIdx_DEPRECATED = InAnimSetIdx;
		GenerateUniqueId();
	}
}

FContextualAnimSceneBindings::FContextualAnimSceneBindings(const UContextualAnimSceneAsset& InSceneAsset)
{
	if (ensureAlways(InSceneAsset.HasValidData()))
	{
		SceneAsset = &InSceneAsset;
		GenerateUniqueId();
	}
}

void FContextualAnimSceneBindings::GenerateUniqueId()
{
	static uint8 IncrementID = 0;
	if (IncrementID >= UINT8_MAX)
	{
		IncrementID = 0;
	}
	++IncrementID;
	Id = IncrementID;
}

void FContextualAnimSceneBindings::AddReferencedObjects(FReferenceCollector& Collector)
{
	if (SceneAsset)
	{
		Collector.AddReferencedObject(SceneAsset);
	}
}

bool FContextualAnimSceneBindings::IsValid() const
{
	return Id != 0 && SceneAsset && SceneAsset->HasValidData() && Num() > 0;
}

void FContextualAnimSceneBindings::Reset()
{
	Id = 0;
	SceneAsset = nullptr;
	SectionIdx_DEPRECATED = INDEX_NONE;
	AnimSetIdx_DEPRECATED = INDEX_NONE;
	Data.Reset();
}

void FContextualAnimSceneBindings::Clear()
{
	Data.Reset();
}

bool FContextualAnimSceneBindings::ShouldSyncAnimation() const
{
	const FContextualAnimSceneBinding* SyncLeader = GetSyncLeader();
	const FContextualAnimSceneSection* Section = SyncLeader ? SceneAsset->GetSection(SyncLeader->GetSectionIdx()) : nullptr;
	if (Section == nullptr || Section->ShouldSyncAnimations() == false)
	{
		return false;
	}

	for (int32 Idx = 0; Idx < Data.Num(); Idx++)
	{
		if (Data[Idx].GetActor() != SyncLeader->GetActor() && Data[Idx].GetSectionIdx() != SyncLeader->GetSectionIdx())
		{
			return false;
		}
	}

	return true;
}

bool FContextualAnimSceneBindings::ShouldBindingSyncAnimation(const FContextualAnimSceneBinding& Binding) const
{
	// Return true if the supplied Binding is not the SyncLeader, is in the same section as the SyncLeader 
	// and SyncAnimation is set to true in the Scene Asset for that section

	const FContextualAnimSceneBinding* SyncLeader = GetSyncLeader();
	const FContextualAnimSceneSection* Section = SyncLeader ? SceneAsset->GetSection(SyncLeader->GetSectionIdx()) : nullptr;
	return Section && Section->ShouldSyncAnimations() && SyncLeader->GetActor() != Binding.GetActor() && SyncLeader->GetSectionIdx() == Binding.GetSectionIdx();
}

bool FContextualAnimSceneBindings::AreAllBindingsInTheSameSection() const
{
	if (Data.Num() > 1)
	{
		const int8 SectionIdx = Data[0].GetSectionIdx();
		for (int32 Idx = 1; Idx < Data.Num(); Idx++)
		{
			if (Data[Idx].GetSectionIdx() != SectionIdx)
			{
				return false;
			}
		}
	}

	return true;
}

const FContextualAnimSceneBinding* FContextualAnimSceneBindings::GetSyncLeader() const
{
	//@TODO: Return first secondary binding as sync leader for now. This may have to be explicitly defined, either in the SceneAsset or when creating the bindings.
	return IsValid() ? Data.FindByPredicate([this](const FContextualAnimSceneBinding& Item) { return GetRoleFromBinding(Item) != SceneAsset->GetPrimaryRole(); }) : nullptr;
}

const FContextualAnimSceneBinding* FContextualAnimSceneBindings::GetPrimaryBinding() const
{
	return IsValid() ? Data.FindByPredicate([this](const FContextualAnimSceneBinding& Item) { return GetRoleFromBinding(Item) == SceneAsset->GetPrimaryRole(); }) : nullptr;
}

bool FContextualAnimSceneBindings::BindActorToRole(AActor& ActorRef, FName Role, int32 SectionIdx, int32 AnimSetIdx)
{
	const UContextualAnimSceneActorComponent* Comp = ActorRef.FindComponentByClass<UContextualAnimSceneActorComponent>();
	if (Comp == nullptr)
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::BindActorToRole. Failed to bind Actor: '%ls' to Role: '%ls'. Reason: Missing SceneActorComp",
			*GetNameSafe(&ActorRef), *Role.ToString());
		return false;
	}

	if (SceneAsset == nullptr)
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::BindActorToRole. Failed to bind Actor: '%ls' (Net Role: %d) to Role: '%ls'. Reason: Invalid SceneAsset",
			*GetNameSafe(&ActorRef), ActorRef.GetLocalRole(), *Role.ToString());
		return false;
	}

	if(const FContextualAnimSceneBinding* Binding = FindBindingByRole(Role))
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::BindActorToRole. Failed to bind Actor: '%ls' to Role: '%ls'. Reason: %ls already bound", 
			*GetNameSafe(&ActorRef), *Role.ToString(), *GetNameSafe(Binding->GetActor()));
		return false;
	}

	const FContextualAnimTrack* AnimTrackPtr = SceneAsset->GetAnimTrack(SectionIdx, AnimSetIdx, Role);
	if(AnimTrackPtr == nullptr)
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::BindActorToRole. Failed to bind Actor: '%ls' to Role: '%ls'. Reason: Can't find valid AnimTrack for it. SceneAsset: %ls SectionIdx: %d AnimSetIdx: %d",
			*GetNameSafe(&ActorRef), *Role.ToString(), *GetNameSafe(SceneAsset), SectionIdx, AnimSetIdx);
		return false;
	}

	Data.Add(FContextualAnimSceneBinding(FContextualAnimSceneBindingContext(&ActorRef), *AnimTrackPtr));

	UpdateBindingOverridesIfNeeded();

	return true;
}

const FContextualAnimTrack& FContextualAnimSceneBindings::GetAnimTrackFromBinding(const FContextualAnimSceneBinding& Binding) const
{
	if(!IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::GetAnimTrackFromBinding Failed. Reason: Invalid Bindings. Bindings ID: %d Num: %d Scene Asset: %ls", 
			GetID(), Num(), *GetNameSafe(GetSceneAsset()));

		return FContextualAnimTrack::EmptyTrack;
	}

	if (const FContextualAnimTrack* AnimTrack = GetSceneAsset()->GetAnimTrack(Binding.SectionIdx, Binding.AnimSetIdx, Binding.AnimTrackIdx))
	{
		return *AnimTrack;
	}

	UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::GetAnimTrackFromBinding Failed. Reason: Can't find AnimTrack for binding. Bindings ID: %d Num: %d Scene Asset: %ls",
		GetID(), Num(), *GetNameSafe(GetSceneAsset()));
	return FContextualAnimTrack::EmptyTrack;
}

const FContextualAnimIKTargetDefContainer& FContextualAnimSceneBindings::GetIKTargetDefContainerFromBinding(const FContextualAnimSceneBinding& Binding) const
{
	if (!IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::GetIKTargetDefContainerFromBinding Failed. Reason: Invalid Bindings. Bindings ID: %d Num: %d Scene Asset: %ls",
			GetID(), Num(), *GetNameSafe(GetSceneAsset()));

		return FContextualAnimIKTargetDefContainer::EmptyContainer;
	}

	return GetSceneAsset()->GetIKTargetDefsForRole(GetRoleFromBinding(Binding));
}

FTransform FContextualAnimSceneBindings::GetIKTargetTransformFromBinding(const FContextualAnimSceneBinding& Binding, const FName& TrackName, float Time) const
{
	if (!IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::GetIKTargetTransformFromBinding Failed. Reason: Invalid Bindings. Bindings ID: %d Num: %d Scene Asset: %ls",
			GetID(), Num(), *GetNameSafe(GetSceneAsset()));

		return FTransform::Identity;
	}

	if (Binding.GetIKTargetData().Tracks.GetNum() > 0)
	{
		return Binding.GetIKTargetTransform(TrackName, Time);
	}

	return GetSceneAsset()->GetIKTargetTransform(Binding.SectionIdx, Binding.AnimSetIdx, Binding.AnimTrackIdx, TrackName, Time);
}

FTransform FContextualAnimSceneBindings::GetAlignmentTransformFromBinding(const FContextualAnimSceneBinding& Binding, const FName& TrackName, float Time) const
{
	if (!IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::GetAlignmentTransformFromBinding Failed. Reason: Invalid Bindings. Bindings ID: %d Num: %d Scene Asset: %ls",
			GetID(), Num(), *GetNameSafe(GetSceneAsset()));

		return FTransform::Identity;
	}

	if (Binding.GetAlignmentData().Tracks.GetNum() > 0)
	{
		return Binding.GetAlignmentTransform(TrackName, Time);
	}

	return GetSceneAsset()->GetAlignmentTransform(Binding.SectionIdx, Binding.AnimSetIdx, Binding.AnimTrackIdx, TrackName, Time);
}

const FName& FContextualAnimSceneBindings::GetRoleFromBinding(const FContextualAnimSceneBinding& Binding) const
{
	return GetAnimTrackFromBinding(Binding).Role;
}

bool FContextualAnimSceneBindings::CheckConditions(const UContextualAnimSceneAsset& SceneAsset, int32 SectionIdx, int32 AnimSetIdx, const TMap<FName, FContextualAnimSceneBindingContext>& Params)
{
	check(SceneAsset.HasValidData());

	auto DoCheck = [&SceneAsset, SectionIdx, AnimSetIdx](const FContextualAnimSceneBindingContext& Primary, const FContextualAnimSceneBindingContext& Querier, const FName& Role)
	{
		AActor* Actor = Querier.GetActor();
		UContextualAnimSceneActorComponent* SceneActorComp = Actor ? Actor->FindComponentByClass<UContextualAnimSceneActorComponent>() : nullptr;
		if (SceneActorComp == nullptr)
		{
			UE_LOGF(LogContextualAnim, Verbose, "\t\t\t Missing ContextualAnimSceneActorComponent on the Actor.");
			return false;
		}
		
		const FContextualAnimTrack* AnimTrack = SceneAsset.GetAnimTrack(SectionIdx, AnimSetIdx, Role);
		if (AnimTrack == nullptr)
		{
			UE_LOGF(LogContextualAnim, Verbose, "\t\t\t Missing AnimTrack in SceneAsset for role '%ls'.", *Role.ToString());
			return false;
		}

		if (AnimTrack->DoesQuerierPassSelectionCriteria(Primary, Querier) == false)
		{
			return false;
		}

		return true;
	};

	// Find the actor that should be bound to the primary Role.
	const FName PrimaryRole = SceneAsset.GetPrimaryRole();
	const FContextualAnimSceneBindingContext* PrimaryPtr = Params.Find(PrimaryRole);
	if (PrimaryPtr == nullptr)
	{
		UE_LOGF(LogContextualAnim, Verbose, "\t\t Missing actor to bind to the primary role '%ls'.", *PrimaryRole.ToString());
		return false;
	}

	// Test primary actor first
	// Passing the same data twice (as primary and querier) feels weird, but this allow us to run the selection mechanism even on the primary actor.
	UE_LOGF(LogContextualAnim, Verbose, "\t\t Checking binding conditions for primary role '%ls' (Actor: %ls)", *PrimaryRole.ToString(), *GetNameSafe(PrimaryPtr->GetActor()));

	if (DoCheck(*PrimaryPtr, *PrimaryPtr, PrimaryRole) == false)
	{
		UE_LOGF(LogContextualAnim, Verbose, "\t\t Actor '%ls' failed to pass some of the conditions for primary role '%ls'.", *GetNameSafe(PrimaryPtr->GetActor()), *PrimaryRole.ToString());
		return false;
	}
	else
	{
		UE_LOGF(LogContextualAnim, Verbose, "\t\t Actor '%ls' passed all the conditions for primary role '%ls'.", *GetNameSafe(PrimaryPtr->GetActor()), *PrimaryRole.ToString());
	}

	// Now test secondary actors
	int32 ValidEntries = 1;
	for (const auto& Pair : Params)
	{
		FName RoleToBind = Pair.Key;
		if (RoleToBind != PrimaryRole)
		{
			UE_LOGF(LogContextualAnim, Verbose, "\t\t Checking binding conditions for role '%ls' (Actor: %ls)", *RoleToBind.ToString(), *GetNameSafe(Pair.Value.GetActor()));
			if (DoCheck(*PrimaryPtr, Pair.Value, RoleToBind) == false)
			{
				UE_LOGF(LogContextualAnim, Verbose, "\t\t Actor '%ls' failed to pass some of the conditions for role '%ls'.", *GetNameSafe(Pair.Value.GetActor()), *RoleToBind.ToString());
				return false;
			}
			else
			{
				UE_LOGF(LogContextualAnim, Verbose, "\t\t Actor '%ls' passed all the conditions for role '%ls'.", *GetNameSafe(Pair.Value.GetActor()), *RoleToBind.ToString());	
				ValidEntries++;
			}
		}
	}

	const int32 NumMandatoryRoles = SceneAsset.GetNumMandatoryRoles(SectionIdx, AnimSetIdx);
	if (ValidEntries < NumMandatoryRoles)
	{
		UE_LOGF(LogContextualAnim, Verbose, "\t Missing mandatory roles %d/%d. SceneAsset: %ls SectionIdx: %d AnimSetIdx: %d",
			ValidEntries, NumMandatoryRoles, *GetNameSafe(&SceneAsset), SectionIdx, AnimSetIdx);

		return false;
	}

	return true;
}

bool FContextualAnimSceneBindings::TryCreateBindings(const UContextualAnimSceneAsset& SceneAsset, int32 SectionIdx, int32 AnimSetIdx, const TMap<FName, FContextualAnimSceneBindingContext>& Params, FContextualAnimSceneBindings& OutBindings)
{
	check(SceneAsset.HasValidData());
	
	OutBindings.Reset();

	if (FContextualAnimSceneBindings::CheckConditions(SceneAsset, SectionIdx, AnimSetIdx, Params))
	{
		OutBindings = FContextualAnimSceneBindings(SceneAsset);
		for (const auto& Pair : Params)
		{
			const FContextualAnimTrack* AnimTrackPtr = SceneAsset.GetAnimTrack(SectionIdx, AnimSetIdx, Pair.Key);
			check(AnimTrackPtr);

			OutBindings.Data.Add(FContextualAnimSceneBinding(Pair.Value, *AnimTrackPtr));
		}

		check(OutBindings.IsValid());
		return true;
	}

	return false;
}

bool FContextualAnimSceneBindings::TryCreateBindings(const UContextualAnimSceneAsset& SceneAsset, int32 SectionIdx, int32 AnimSetIdx, const FContextualAnimSceneBindingContext& Primary, const FContextualAnimSceneBindingContext& Secondary, FContextualAnimSceneBindings& OutBindings)
{
	check(SceneAsset.HasValidData());

	OutBindings.Reset();

	const TArray<FContextualAnimRoleDefinition>& Roles = SceneAsset.GetRolesAsset()->Roles;
	if (Roles.Num() > 2)
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::TryCreateBindings Failed. Reason: Trying to create bindings with two actors for a SceneAsset with more than two roles. SceneAsset: %ls Num Roles: %d SectionIdx: %d AnimSetIdx: %d",
			*GetNameSafe(&SceneAsset), Roles.Num(), SectionIdx, AnimSetIdx);

		return false;
	}

	TMap<FName, FContextualAnimSceneBindingContext> Params;
	for(const FContextualAnimRoleDefinition& RoleDef : Roles)
	{
		const FName PrimaryRole = SceneAsset.GetPrimaryRole();
		Params.Add(RoleDef.Name, (RoleDef.Name == PrimaryRole) ? Primary : Secondary);
	}

	return TryCreateBindings(SceneAsset, SectionIdx, AnimSetIdx, Params, OutBindings);
}

int32 FContextualAnimSceneBindings::FindAnimSet(const UContextualAnimSceneAsset& SceneAsset, int32 SectionIdx, const TMap<FName, FContextualAnimSceneBindingContext>& Params)
{
	check(SceneAsset.HasValidData());

	const FContextualAnimSceneSection* Section = SceneAsset.GetSection(SectionIdx);
	if (Section == nullptr)
	{
		return INDEX_NONE;
	}

	int32 AnimSetIdxSelected = INDEX_NONE;
	const int32 NumSets = Section->GetNumAnimSets();
	int32 NumValid = 0;
	
	UE_LOGF(LogContextualAnim, Verbose, "Find AnimSet in Section '%d' ('%ls'). NumSets: %d. SceneAsset: %ls", 
		SectionIdx, *Section->GetName().ToString(), NumSets, *GetNameSafe(&SceneAsset));

	if (NumSets == 1)
	{
		const FContextualAnimSet* AnimSet = Section->GetAnimSet(0);
		UE_LOGF(LogContextualAnim, Verbose, "\t Checking binding conditions for AnimSet '0' ('%ls').", *AnimSet->Name.ToString());

		if (CheckConditions(SceneAsset, SectionIdx, 0, Params))
		{
			AnimSetIdxSelected = 0;
			NumValid = 1;

			UE_LOGF(LogContextualAnim, Verbose, "\t AnimSet '0' ('%ls') can be selected", *AnimSet->Name.ToString());
		}
		else
		{
			UE_LOGF(LogContextualAnim, Verbose, "\t AnimSet '0' ('%ls') can NOT be selected.", *AnimSet->Name.ToString());
		}
	}
	else if (NumSets > 1)
	{
		TArray<TTuple<int32, float>, TInlineAllocator<5>> ValidSets; // 0: AnimSetIdx, 1: AnimSetRandomWeight

		float TotalWeight = 0;
		for (int32 AnimSetIdx = 0; AnimSetIdx < NumSets; AnimSetIdx++)
		{
			const FContextualAnimSet* AnimSet = Section->GetAnimSet(AnimSetIdx);
			UE_LOGF(LogContextualAnim, Verbose, "\t Checking binding conditions for AnimSet '%d' ('%ls').", AnimSetIdx, *AnimSet->Name.ToString());

			if (CheckConditions(SceneAsset, SectionIdx, AnimSetIdx, Params))
			{
				const float AnimSetRandomWeight = FMath::Max(AnimSet->RandomWeight, 0);
				ValidSets.Add(MakeTuple(AnimSetIdx, AnimSetRandomWeight));
				TotalWeight += AnimSetRandomWeight;

				UE_LOGF(LogContextualAnim, Verbose, "\t AnimSet '%d' ('%ls') can be selected. Adding it to the list of valid sets with a random weight of %.2f.", 
					AnimSetIdx, *AnimSet->Name.ToString(), AnimSetRandomWeight);
			}
			else
			{
				UE_LOGF(LogContextualAnim, Verbose, "\t AnimSet '%d' ('%ls') can NOT be selected.", 
					AnimSetIdx, *Section->GetAnimSet(AnimSetIdx)->Name.ToString());
			}
		}

		// Shuffle the list of valid sets to add an extra layer of randomness. 
		Algo::RandomShuffle(ValidSets);

		NumValid = ValidSets.Num();
		float RandomValue = FMath::RandRange(0.f, TotalWeight);
		for (int32 Idx = 0; Idx < NumValid; Idx++)
		{
			RandomValue -= FMath::Max(ValidSets[Idx].Get<1>(), 0);
			if (RandomValue <= 0)
			{
				AnimSetIdxSelected = ValidSets[Idx].Get<0>();
				break;
			}
		}
	}

	if (AnimSetIdxSelected != INDEX_NONE)
	{
		UE_LOGF(LogContextualAnim, Verbose, "Find AnimSet Result: SUCCESS. %d/%d AnimSets have passed the binding conditions. AnimSet '%d' ('%ls') was selected.", 
			NumValid, NumSets, AnimSetIdxSelected, *SceneAsset.GetSection(SectionIdx)->GetAnimSet(AnimSetIdxSelected)->Name.ToString());
	}
	else
	{
		UE_LOGF(LogContextualAnim, Verbose, "Find AnimSet Result: FAILURE. No AnimSet passed the binding conditions.");
	}

	return AnimSetIdxSelected;
}

bool FContextualAnimSceneBindings::TryCreateBindings(const UContextualAnimSceneAsset& SceneAsset, int32 SectionIdx, const TMap<FName, FContextualAnimSceneBindingContext>& Params, FContextualAnimSceneBindings& OutBindings)
{
	check(SceneAsset.HasValidData());
	OutBindings.Reset();

	const int32 AnimSetIdxSelected = FindAnimSet(SceneAsset, SectionIdx, Params);
	if (AnimSetIdxSelected != INDEX_NONE)
	{
		OutBindings = FContextualAnimSceneBindings(SceneAsset);
		for (const auto& Pair : Params)
		{
			const FContextualAnimTrack* AnimTrackPtr = SceneAsset.GetAnimTrack(SectionIdx, AnimSetIdxSelected, Pair.Key);
			check(AnimTrackPtr);

			OutBindings.Data.Add(FContextualAnimSceneBinding(Pair.Value, *AnimTrackPtr));
		}

		check(OutBindings.IsValid());
		return true;
	}

	return false;
}

int32 FContextualAnimSceneBindings::FindAnimSetForTransitionTo(int32 NewSectionIdx) const
{
	if (!IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::FindAnimSetForTransition Invalid Bindings");
		return INDEX_NONE;
	}

	const FContextualAnimSceneSection* Section = GetSceneAsset()->GetSection(NewSectionIdx);
	if (Section == nullptr)
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::FindAnimSetForTransition. Invalid NewSectionIdx %d", NewSectionIdx);
		return INDEX_NONE;
	}

	TMap<FName, FContextualAnimSceneBindingContext> Params;
	Params.Reserve(Num());
	for (const FContextualAnimSceneBinding& Binding : Data)
	{
		Params.Add(GetRoleFromBinding(Binding), Binding.GetContext());
	}

	const int32 AnimSetIdxSelected = FContextualAnimSceneBindings::FindAnimSet(*GetSceneAsset(), NewSectionIdx, Params);
	return AnimSetIdxSelected;
}

bool FContextualAnimSceneBindings::TryCreateBindings(const UContextualAnimSceneAsset& SceneAsset, int32 SectionIdx, const FContextualAnimSceneBindingContext& Primary, const FContextualAnimSceneBindingContext& Secondary, FContextualAnimSceneBindings& OutBindings)
{
	check(SceneAsset.HasValidData());

	OutBindings.Reset();

	const TArray<FContextualAnimRoleDefinition>& Roles = SceneAsset.GetRolesAsset()->Roles;
	if (Roles.Num() > 2)
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::TryCreateBindings Failed. Reason: Trying to create bindings with two actors for a SceneAsset with more than two roles. SceneAsset: %ls Num Roles: %d SectionIdx: %d",
			*GetNameSafe(&SceneAsset), Roles.Num(), SectionIdx);

		return false;
	}

	TMap<FName, FContextualAnimSceneBindingContext> Params;
	for (const FContextualAnimRoleDefinition& RoleDef : Roles)
	{
		const FName PrimaryRole = SceneAsset.GetPrimaryRole();
		Params.Add(RoleDef.Name, (RoleDef.Name == PrimaryRole) ? Primary : Secondary);
	}

	return TryCreateBindings(SceneAsset, SectionIdx, Params, OutBindings);
}


void FContextualAnimSceneBindings::CalculateWarpPoints(TArray<FContextualAnimWarpPoint>& OutWarpPoints) const
{
	// DEPRECATED: Use Section Index from Primary Binding until removed

	const FContextualAnimSceneBinding* Binding = IsValid() ? GetPrimaryBinding() : nullptr;
	if (Binding)
	{
		CalculateWarpPoints(OutWarpPoints, Binding->GetSectionIdx());
	}
}

void FContextualAnimSceneBindings::CalculateWarpPoints(TArray<FContextualAnimWarpPoint>& OutWarpPoints, int32 SectionIdx) const
{
	if (IsValid())
	{
		if (const FContextualAnimSceneSection* Section = GetSceneAsset()->GetSection(SectionIdx))
		{
			for (const FContextualAnimWarpPointDefinition& Def : Section->GetWarpPointDefinitions())
			{
				FContextualAnimWarpPoint& WarpPoint = OutWarpPoints.AddDefaulted_GetRef();
				CalculateWarpPoint(Def, WarpPoint);
			}
		}
	}
}

bool FContextualAnimSceneBindings::CalculateWarpPoint(const FContextualAnimWarpPointDefinition& WarpPointDef, FContextualAnimWarpPoint& OutWarpPoint) const
{
	if (!IsValid())
	{
		const UContextualAnimSceneAsset* Asset = SceneAsset.Get();
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::CalculateWarpPoint failed. Reason: Invalid Bindings. Id: %d Asset: %ls HasValidData: %d Num: %d",
			GetID(), *GetNameSafe(Asset), Asset ? Asset->HasValidData() : 0, Num());

		return false;
	}

#if ENABLE_VISUAL_LOG
	// Helper to VLog a successful warp point calculation
	auto VLogWarpPointSuccess = [this, &WarpPointDef, &OutWarpPoint](const TCHAR* ModeName)
	{
		if (!FVisualLogger::IsRecording())
		{
			return;
		}
		const FContextualAnimSceneBinding* VLogBinding = GetPrimaryBinding();
		const AActor* VLogOwner = VLogBinding ? VLogBinding->GetActor() : nullptr;
		if (VLogOwner)
		{
			const FVector Loc = OutWarpPoint.Transform.GetLocation();
			const FQuat Rot = OutWarpPoint.Transform.GetRotation();
			UE_VLOG_LOCATION(VLogOwner, LogContextualAnim, Log, Loc, 12.f, FColor::Orange, TEXT("%s (%s)"), *OutWarpPoint.Name.ToString(), ModeName);
			UE_VLOG_ARROW(VLogOwner, LogContextualAnim, Log, Loc, Loc + Rot.GetForwardVector() * 60.f, FColor::Orange, TEXT("Fwd"));
			UE_VLOG_ARROW(VLogOwner, LogContextualAnim, Log, Loc, Loc + Rot.GetRightVector() * 30.f, FColor::Red, TEXT(""));
			UE_VLOG_ARROW(VLogOwner, LogContextualAnim, Log, Loc, Loc + Rot.GetUpVector() * 30.f, FColor::Blue, TEXT(""));
			UE_VLOG(VLogOwner, LogContextualAnim, Log, TEXT("CalculateWarpPoint OK: %s Mode:%s Loc:%s Rot:%s Asset:%s"),
				*OutWarpPoint.Name.ToString(), ModeName, *Loc.ToCompactString(), *OutWarpPoint.Transform.Rotator().ToCompactString(), *GetNameSafe(SceneAsset.Get()));
		}
	};
#endif

	if (WarpPointDef.Mode == EContextualAnimWarpPointDefinitionMode::PrimaryActor)
	{
		if(const FContextualAnimSceneBinding* PrimaryBinding = GetPrimaryBinding())
		{
			OutWarpPoint.Name = WarpPointDef.WarpTargetName;
			OutWarpPoint.Transform = PrimaryBinding->GetTransform();

#if ENABLE_VISUAL_LOG
			VLogWarpPointSuccess(TEXT("PrimaryActor"));
#endif
			return true;
		}
		else
		{
			UE_LOGF(LogContextualAnim, VeryVerbose, "FContextualAnimSceneBindings::CalculateWarpPoint failed. Reason: Can't find Primary Binding. Asset: %ls WarpPointDefinitionMode: PrimaryActor WarpTargetName: %ls",
				*GetNameSafe(SceneAsset.Get()), *WarpPointDef.WarpTargetName.ToString());
		}
	}
	else if (WarpPointDef.Mode == EContextualAnimWarpPointDefinitionMode::Socket)
	{
		if (const FContextualAnimSceneBinding* PrimaryBinding = GetPrimaryBinding())
		{
			if (UMeshComponent* Component = UContextualAnimUtilities::TryGetMeshComponentWithSocket(PrimaryBinding->GetActor(), WarpPointDef.SocketName))
			{
				const FTransform SocketTransform = Component->GetSocketTransform(WarpPointDef.SocketName, ERelativeTransformSpace::RTS_Actor);
				FTransform WarpPointTransform = SocketTransform * PrimaryBinding->GetTransform();
				WarpPointTransform.SetScale3D(FVector(1.f));

				OutWarpPoint.Name = WarpPointDef.WarpTargetName;
				OutWarpPoint.Transform = WarpPointTransform;

#if ENABLE_VISUAL_LOG
				if (FVisualLogger::IsRecording())
				{
					const AActor* VLogOwner = PrimaryBinding->GetActor();
					const FVector Loc = WarpPointTransform.GetLocation();
					const FVector SocketLoc = (SocketTransform * PrimaryBinding->GetTransform()).GetLocation();
					UE_VLOG_LOCATION(VLogOwner, LogContextualAnim, Log, Loc, 8.f, FColor::Orange, TEXT("CalcWP [%s] (Socket)"), *OutWarpPoint.Name.ToString());
					UE_VLOG_SEGMENT(VLogOwner, LogContextualAnim, Log, PrimaryBinding->GetTransform().GetLocation(), SocketLoc, FColor::Purple, TEXT("Socket:%s"), *WarpPointDef.SocketName.ToString());
					UE_VLOG(VLogOwner, LogContextualAnim, Log, TEXT("CalculateWarpPoint OK: %s Mode:Socket Socket:%s Loc:%s Actor:%s"),
						*OutWarpPoint.Name.ToString(), *WarpPointDef.SocketName.ToString(), *Loc.ToCompactString(), *GetNameSafe(PrimaryBinding->GetActor()));
				}
#endif
				return true;
			}
			else
			{
				UE_LOGF(LogContextualAnim, VeryVerbose, "FContextualAnimSceneBindings::CalculateWarpPoint failed. Reason: Can't find socket used as warp point in primary actor. Asset: %ls WarpPointDefinitionMode: Socket WarpTargetName: %ls SocketName: %ls Primary Actor: %ls",
					*GetNameSafe(SceneAsset.Get()), *WarpPointDef.WarpTargetName.ToString(), *WarpPointDef.SocketName.ToString(), *GetNameSafe(PrimaryBinding->GetActor()));
			}
		}
		else
		{
			UE_LOGF(LogContextualAnim, VeryVerbose, "FContextualAnimSceneBindings::CalculateWarpPoint failed. Reason: Can't find Primary Binding. Asset: %ls WarpPointDefinitionMode: Socket WarpTargetName: %ls SocketName: %ls",
				*GetNameSafe(SceneAsset.Get()), *WarpPointDef.WarpTargetName.ToString(), *WarpPointDef.SocketName.ToString());
		}
	}
	else if (WarpPointDef.Mode == EContextualAnimWarpPointDefinitionMode::Custom)
	{
		const FContextualAnimWarpPointCustomParams& Params = WarpPointDef.Params;

		if (const FContextualAnimSceneBinding* Binding = FindBindingByRole(Params.Origin))
		{
			OutWarpPoint.Name = WarpPointDef.WarpTargetName;
			if (Params.bAlongClosestDistance)
			{
				if (const FContextualAnimSceneBinding* OtherBinding = FindBindingByRole(Params.OtherRole))
				{
					const FTransform T1 = Binding->GetTransform();
					const FTransform T2 = OtherBinding->GetTransform();

					OutWarpPoint.Transform.SetLocation(FMath::Lerp<FVector>(T1.GetLocation(), T2.GetLocation(), Params.Weight));
					OutWarpPoint.Transform.SetRotation((T2.GetLocation() - T1.GetLocation()).GetSafeNormal2D().ToOrientationQuat());

#if ENABLE_VISUAL_LOG
					if (FVisualLogger::IsRecording())
					{
						const AActor* VLogOwner = Binding->GetActor();
						const FVector Loc = OutWarpPoint.Transform.GetLocation();
						UE_VLOG_LOCATION(VLogOwner, LogContextualAnim, Log, Loc, 8.f, FColor::Orange, TEXT("CalcWP [%s] (Custom Lerp)"), *OutWarpPoint.Name.ToString());
						UE_VLOG_LOCATION(VLogOwner, LogContextualAnim, Log, T1.GetLocation(), 5.f, FColor::White, TEXT("Origin:%s"), *Params.Origin.ToString());
						UE_VLOG_LOCATION(VLogOwner, LogContextualAnim, Log, T2.GetLocation(), 5.f, FColor::White, TEXT("Other:%s"), *Params.OtherRole.ToString());
						UE_VLOG_SEGMENT(VLogOwner, LogContextualAnim, Log, T1.GetLocation(), T2.GetLocation(), FColor::White, TEXT("w=%.2f"), Params.Weight);
						UE_VLOG(VLogOwner, LogContextualAnim, Log, TEXT("CalculateWarpPoint OK: %s Mode:Custom(Lerp) Origin:%s Other:%s Weight:%.2f Loc:%s"),
							*OutWarpPoint.Name.ToString(), *Params.Origin.ToString(), *Params.OtherRole.ToString(), Params.Weight, *Loc.ToCompactString());
					}
#endif
					return true;
				}
				else
				{
					UE_LOGF(LogContextualAnim, VeryVerbose, "FContextualAnimSceneBindings::CalculateWarpPoint failed. Reason: Can't find binding for Params.OtherRole. Asset: %ls WarpPointDefinitionMode: Custom WarpTargetName: %ls Params.OtherRole: %ls",
						*GetNameSafe(SceneAsset.Get()), *WarpPointDef.WarpTargetName.ToString(), *Params.OtherRole.ToString());
				}
			}
			else
			{
				OutWarpPoint.Transform = Binding->GetTransform();

#if ENABLE_VISUAL_LOG
				VLogWarpPointSuccess(TEXT("Custom"));
#endif
				return true;
			}
		}
		else
		{
			UE_LOGF(LogContextualAnim, VeryVerbose, "FContextualAnimSceneBindings::CalculateWarpPoint failed. Reason: Can't find binding for Params.Origin. Asset: %ls WarpPointDefinitionMode: Custom WarpTargetName: %ls Params.Origin: %ls",
				*GetNameSafe(SceneAsset.Get()), *WarpPointDef.WarpTargetName.ToString(), *Params.Origin.ToString());
		}
	}

#if ENABLE_VISUAL_LOG
	if (FVisualLogger::IsRecording())
	{
		const FContextualAnimSceneBinding* VLogBinding = GetPrimaryBinding();
		const AActor* VLogOwner = VLogBinding ? VLogBinding->GetActor() : nullptr;
		if (VLogOwner)
		{
			UE_VLOG(VLogOwner, LogContextualAnim, Warning, TEXT("CalculateWarpPoint FAILED: %s Mode:%d Asset:%s"),
				*WarpPointDef.WarpTargetName.ToString(), (int32)WarpPointDef.Mode, *GetNameSafe(SceneAsset.Get()));
		}
	}
#endif

	return false;
}

void FContextualAnimSceneBindings::TransitionTo(int32 NewSectionIdx, int32 NewAnimSetIdx)
{
	if (!IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "FContextualAnimSceneBindings::TransitionTo NewSectionIdx: %d NewAnimSetIdx: %d Failed. Reason: Invalid Bindings. Bindings ID: %d Num: %d Scene Asset: %ls.",
			NewSectionIdx, NewAnimSetIdx, GetID(), Num(), *GetNameSafe(GetSceneAsset()));
		return;
	}

	if (const FContextualAnimSet* AnimSet = SceneAsset->GetAnimSet(NewSectionIdx, NewAnimSetIdx))
	{
#if ENABLE_VISUAL_LOG
		if (FVisualLogger::IsRecording())
		{
			const FContextualAnimSceneBinding* PrimaryBinding = GetPrimaryBinding();
			const AActor* VLogOwner = PrimaryBinding ? PrimaryBinding->GetActor() : nullptr;
			if (VLogOwner)
			{
				const FContextualAnimSceneSection* OldSection = PrimaryBinding ? SceneAsset->GetSection(PrimaryBinding->GetSectionIdx()) : nullptr;
				UE_VLOG(VLogOwner, LogContextualAnim, Log, TEXT("TransitionTo: OldSect:%d OldSet:%d -> NewSect:%d NewSet:%d Asset:%s"),
					PrimaryBinding ? PrimaryBinding->GetSectionIdx() : -1, PrimaryBinding ? PrimaryBinding->GetAnimSetIdx() : -1,
					NewSectionIdx, NewAnimSetIdx, *GetNameSafe(SceneAsset.Get()));
				for (const FContextualAnimSceneBinding& Binding : Data)
				{
					UE_VLOG(VLogOwner, LogContextualAnim, Log, TEXT("  TransitionTo Binding: Actor:%s Role:%s OldAnim:%s"),
						*GetNameSafe(Binding.GetActor()), *GetRoleFromBinding(Binding).ToString(), *GetNameSafe(Binding.GetAnimation()));
				}
			}
		}
#endif

		for (FContextualAnimSceneBinding& Binding : Data)
		{
			if (const FContextualAnimTrack* AnimTrack = SceneAsset->GetAnimTrack(NewSectionIdx, NewAnimSetIdx, GetRoleFromBinding(Binding)))
			{
				Binding.SetAnimTrack(*AnimTrack);
			}
		}
	}
}

bool FContextualAnimSceneBindings::RemoveActor(AActor& ActorRef)
{
	for (int32 Idx = 0; Idx < Data.Num(); Idx++)
	{
		if (Data[Idx].GetActor() == &ActorRef)
		{
			Data.RemoveAt(Idx);
			return true;
		}
	}

	return false;
}

const FTransform* FContextualAnimSceneBindings::FindWarpPointTransform(const FContextualAnimSet& AnimSet, const FName& WarpTargetName) const
{
	if (const FTransform* Override = WarpPointOverrides.Find(WarpTargetName))
	{
		return Override;
	}
	return AnimSet.WarpPoints.Find(WarpTargetName);
}

void FContextualAnimSceneBindings::SetOverrideProvider(const TScriptInterface <IContextualAnimOverrideInterface>& Provider)
{
	OverrideProviderInterface = Provider;
	UpdateBindingOverridesIfNeeded();
}

bool FContextualAnimSceneBindings::UpdateBindingOverridesIfNeeded()
{
	if (OverrideProviderInterface == nullptr)
	{
		WarpPointOverrides.Reset();
		return false;
	}

	if (SceneAsset == nullptr)
	{
		WarpPointOverrides.Reset();
		return false;
	}

	for (FContextualAnimSceneBinding& Binding : Data)
	{
		const FContextualAnimTrack* AnimTrack = SceneAsset->GetAnimTrack(Binding.SectionIdx, Binding.AnimSetIdx, GetRoleFromBinding(Binding));
		if (AnimTrack)
		{
			FContextualAnimationOverrideData OverrideData(*AnimTrack);
			if (OverrideProviderInterface->GetCASAnimationDataOverride(Binding, *this, *AnimTrack, OverrideData))
			{
				Binding.SetOverrideData(OverrideData);

#if ENABLE_VISUAL_LOG
				if (FVisualLogger::IsRecording())
				{
					const AActor* VLogOwner = Binding.GetActor();
					const FName Role = GetRoleFromBinding(Binding);
					const TSoftObjectPtr<UAnimSequenceBase> OrigAnim = AnimTrack->Animation ? TSoftObjectPtr<UAnimSequenceBase>(AnimTrack->Animation.Get()) : AnimTrack->GetSoftAnimation();
					const TSoftObjectPtr<UAnimSequenceBase> OverrideAnim = OverrideData.GetEffectiveSoftAnimation();
					const bool bAnimChanged = OverrideAnim.ToSoftObjectPath() != OrigAnim.ToSoftObjectPath();
					UE_VLOG(VLogOwner, LogContextualAnim, Log, TEXT("CAS Override applied: Role:%s OrigAnim:%s OverrideAnim:%s AnimChanged:%d"),
						*Role.ToString(), *OrigAnim.ToString(), *OverrideAnim.ToString(), bAnimChanged ? 1 : 0);
				}
#endif
			}
		}
	}

	// Try to regenerate warp points and alignment tracks for cases where animations are already loaded at this point.
	// If not, TryPlayAnimation will try again once all the animations are loaded
	TryRecomputeWarpPointOverrides();

	for (FContextualAnimSceneBinding& Binding : Data)
	{
		TryRecomputeAlignmentTrackForBinding(Binding);
	}

	return true;
}

bool FContextualAnimSceneBindings::AreAllAnimationsLoaded() const
{
	for (const FContextualAnimSceneBinding& Binding : Data)
	{
		if (Binding.HasAnimation() && !Binding.IsAnimationLoaded())
		{
			return false;
		}
	}

	return true;
}

bool FContextualAnimSceneBindings::TryRecomputeWarpPointOverrides()
{
	const FContextualAnimSceneBinding* PrimaryBinding = SceneAsset ? GetPrimaryBinding() : nullptr;
	const FContextualAnimSceneSection* Section = PrimaryBinding ? SceneAsset->GetSection(PrimaryBinding->GetSectionIdx()) : nullptr;
	if (Section == nullptr)
	{
		WarpPointOverrides.Reset();
		return false;
	}

	// Can't recompute until every animation is loaded
	if (!AreAllAnimationsLoaded())
	{
		return false;
	}

	TMap<FName, UContextualAnimUtilities::FWarpPointRoleData> RoleData;
	UContextualAnimUtilities::BuildWarpPointRoleData(*this, RoleData);
	UContextualAnimUtilities::ComputeWarpPointTransforms(*SceneAsset, *Section, RoleData, WarpPointOverrides);

#if ENABLE_VISUAL_LOG
	if (FVisualLogger::IsRecording())
	{
		const FContextualAnimSet* AnimSet = Section->GetAnimSet(PrimaryBinding->GetAnimSetIdx());
		const AActor* VLogOwner = PrimaryBinding->GetActor();
		for (const TPair<FName, FTransform>& Pair : WarpPointOverrides)
		{
			const FTransform* OriginalWP = AnimSet ? AnimSet->WarpPoints.Find(Pair.Key) : nullptr;
			if (OriginalWP)
			{
				const float Dist = FVector::Dist(OriginalWP->GetLocation(), Pair.Value.GetLocation());
				UE_VLOG(VLogOwner, LogContextualAnim, Log, TEXT("WarpPoint Override: %s Original:%s New:%s Diff:%.2f"),
					*Pair.Key.ToString(), *OriginalWP->GetLocation().ToCompactString(), *Pair.Value.GetLocation().ToCompactString(), Dist);
			}
			else
			{
				UE_VLOG(VLogOwner, LogContextualAnim, Log, TEXT("WarpPoint Override: %s New:%s (no original)"),
					*Pair.Key.ToString(), *Pair.Value.GetLocation().ToCompactString());
			}
		}
	}
#endif

	return true;
}

bool FContextualAnimSceneBindings::TryRecomputeAlignmentTrackForBinding(FContextualAnimSceneBinding& Binding)
{
	if (!Binding.bAlignmentRegenPending)
	{
		return false;
	}

	// Nothing to do if ShouldPrecomputeAlignmentTracks is false in the scene asset
	if (SceneAsset == nullptr || !SceneAsset->ShouldPrecomputeAlignmentTracks())
	{
		Binding.bAlignmentRegenPending = false;
		return false;
	}

	// Nothing to do if animations are not loaded yet
	if ((Binding.HasAnimation() && !Binding.IsAnimationLoaded()) || !AreAllAnimationsLoaded())
	{
		return false;
	}

	UContextualAnimUtilities::GenerateAlignmentTrack(*SceneAsset, Binding, *this, Binding.GetAlignmentData());
	Binding.bAlignmentRegenPending = false;
	return true;
}

bool FContextualAnimSceneBindings::TryRecomputeIKTargetTrackForBinding(FContextualAnimSceneBinding& Binding)
{
	if (!Binding.bIKTargetsRegenPending)
	{
		return false;
	}

	// Nothing to do if involved animations are not loaded yet
	if ((Binding.HasAnimation() && !Binding.IsAnimationLoaded()) || !AreIKTargetRoleAnimationsLoaded(Binding))
	{
		return false;
	}

	UContextualAnimUtilities::GenerateIKTargetTrack(*SceneAsset, Binding, *this, Binding.GetIKTargetData());
	Binding.bIKTargetsRegenPending = false;
	return true;
}

bool FContextualAnimSceneBindings::AreIKTargetRoleAnimationsLoaded(const FContextualAnimSceneBinding& Binding) const
{
	if (SceneAsset == nullptr)
	{
		return false;
	}

	const FName& Role = GetRoleFromBinding(Binding);
	const TArray<FContextualAnimIKTargetDefinition>& IKTargetDefs = SceneAsset->GetIKTargetDefsForRole(Role).IKTargetDefs;
	for (const FContextualAnimIKTargetDefinition& IKTargetDef : IKTargetDefs)
	{
		if (IKTargetDef.Provider == EContextualAnimIKTargetProvider::Autogenerated)
		{
			const FContextualAnimSceneBinding* TargetBinding = FindBindingByRole(IKTargetDef.TargetRoleName);
			if (TargetBinding && TargetBinding->HasAnimation() && !TargetBinding->IsAnimationLoaded())
			{
				return false;
			}
		}
	}

	return true;
}
