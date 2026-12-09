// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ContextualAnimSceneActorComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "ContextualAnimSelectionCriterion.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimUtilities.h"
#include "AnimNotifyState_IKWindow.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "MeshElementCollector.h"
#include "Net/UnrealNetwork.h"
#include "Rig/IKRigDataTypes.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Physics/PhysicsInterfaceTypes.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "PrimitiveDrawingUtils.h"
#include "MotionWarpingComponent.h"
#include "Engine/World.h"
#include "SceneView.h"
#include "TimerManager.h"
#include "Engine/CollisionProfile.h"
#include "VisualLogger/VisualLogger.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ContextualAnimSceneActorComponent)

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
TAutoConsoleVariable<int32> CVarContextualAnimIKDebug(TEXT("a.ContextualAnim.IK.Debug"), 0, TEXT("Draw Debug IK Targets"));
TAutoConsoleVariable<float> CVarContextualAnimIKDrawDebugLifetime(TEXT("a.ContextualAnim.IK.DrawDebugLifetime"), 0, TEXT("Draw Debug Duration"));
#endif

namespace ContextualAnimSceneActorComponentCVars
{
	static bool bLeaveSceneOnEndPlay = true;
	static FAutoConsoleVariableRef CVarLeaveSceneOnEndPlay(
		TEXT("a.ContextualAnim.LeaveSceneOnEndPlay"), bLeaveSceneOnEndPlay,
		TEXT("If true, will call LeaveScene on EndPlay of each actor if they're in an active scene."),
		ECVF_Default);

	static bool bLocalPrediction = false;
	static FAutoConsoleVariableRef CVarLocalPrediction(
		TEXT("a.ContextualAnim.LocalPrediction"), bLocalPrediction,
		TEXT("When enabled, the local player predicts contextual animation scene starts and transitions without waiting for server confirmation."),
		ECVF_Default);

	static bool bAllowClientAuthoritativeRPCs = true;
	static FAutoConsoleVariableRef CVarAllowClientAuthoritativeRPCs(
		TEXT("a.ContextualAnim.AllowClientAuthoritativeRPCs"), bAllowClientAuthoritativeRPCs,
		TEXT("When true, clients may initiate contextual anim scenes/transitions via Server RPCs."),
		ECVF_Default);

	static bool bPredictionCatchUpPlayRate = true;
	static FAutoConsoleVariableRef CVarPredictionCatchUpPlayRate(
		TEXT("a.ContextualAnim.PredictionCatchUpPlayRate"), bPredictionCatchUpPlayRate,
		TEXT("When enabled, the server adjusts montage play rate to compensate for network latency during predicted scenes."),
		ECVF_Default);

	static float MaxPredictionCatchUpPlayRate = 1.5f;
	static FAutoConsoleVariableRef CVarMaxPredictionCatchUpPlayRate(
		TEXT("a.ContextualAnim.MaxPredictionCatchUpPlayRate"), MaxPredictionCatchUpPlayRate,
		TEXT("Maximum play rate the server will use when catching up to the client's predicted animation."),
		ECVF_Default);

	static bool bIgnoreMoveInput = true;
	static FAutoConsoleVariableRef CVarIgnoreMoveInput(
		TEXT("a.ContextualAnim.IgnoreMoveInput"), bIgnoreMoveInput,
		TEXT("When enabled, blocks player movement input during contextual animation scenes."),
		ECVF_Default);

	static float IgnoreMoveInputSafetyTimeoutBuffer = 1.f;
	static FAutoConsoleVariableRef CVarIgnoreMoveInputSafetyTimeoutBuffer(
		TEXT("a.ContextualAnim.IgnoreMoveInputSafetyTimeoutBuffer"), IgnoreMoveInputSafetyTimeoutBuffer,
		TEXT("Extra seconds added to animation duration for the safety timeout that force-restores movement input."),
		ECVF_Default);

	static float AsyncLoadAnimationDebugDelaySeconds = 0.f;
	static FAutoConsoleVariableRef CVarAsyncLoadAnimationDebugDelaySeconds(
		TEXT("a.ContextualAnim.AsyncLoadAnimationDebugDelaySeconds"), AsyncLoadAnimationDebugDelaySeconds,
		TEXT("Extra delay in seconds applied after the async montage load completes before playback starts. For testing purposes only."),
		ECVF_Default);

	static float MaxSyncedLoadWaitSeconds = 3.f;
	static FAutoConsoleVariableRef CVarMaxSyncedLoadWaitSeconds(
		TEXT("a.ContextualAnim.MaxSyncedLoadWaitSeconds"), MaxSyncedLoadWaitSeconds,
		TEXT("Safety timeout in seconds for the load barrier. If not every animated actor in the interaction has loaded within this time, playback starts anyway so a failed load can't block the interaction forever."),
		ECVF_Default);

	static float PreloadReleaseDelaySeconds = 3.f;
	static FAutoConsoleVariableRef CVarPreloadReleaseDelaySeconds(
		TEXT("a.ContextualAnim.PreloadReleaseDelaySeconds"), PreloadReleaseDelaySeconds,
		TEXT("Grace period in seconds before preloaded animations are released after the last preload request is dropped. 0 = release immediately."),
		ECVF_Default);

	static float MaxWarpPointValidationDistance = 500.f;
	static FAutoConsoleVariableRef CVarMaxWarpPointValidationDistance(
		TEXT("a.ContextualAnim.MaxWarpPointValidationDistance"), MaxWarpPointValidationDistance,
		TEXT("Distance a client-provided warp point may deviate from the server-recomputed one before the predicted start/transition is rejected. 0 = disable validation."),
		ECVF_Default);
}

void FContextualAnimRepData::IncrementRepCounter()
{
	static uint8 Counter = 0;
	if (Counter >= UINT8_MAX)
	{
		Counter = 0;
	}
	++Counter;
	RepCounter = Counter;
}

static int32 CalculateWarpPointsForBindings(const FContextualAnimSceneBindings& Bindings, int32 SectionIdx, int32 AnimSetIdx, TArray<FContextualAnimWarpPoint>& OutWarpPoints)
{
	const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset();
	if (Asset == nullptr)
	{
		UE_LOGF(LogContextualAnim, Warning, "CalculateWarpPointsForBindings Invalid Scene Asset. Bindings Id: %d Bindings Num: %d SectionIdx: %d AnimSetIdx: %d", Bindings.GetID(), Bindings.Num(), SectionIdx, AnimSetIdx);
		return 0;
	}

	const FContextualAnimSceneSection* Section = Asset->GetSection(SectionIdx);
	if (Section == nullptr)
	{
		UE_LOGF(LogContextualAnim, Warning, "CalculateWarpPointsForBindings Invalid Section. Bindings Id: %d Bindings Num: %d SectionIdx: %d AnimSetIdx: %d", Bindings.GetID(), Bindings.Num(), SectionIdx, AnimSetIdx);
		return 0;
	}

	OutWarpPoints.Reset(Section->GetWarpPointDefinitions().Num());
	for (const FContextualAnimWarpPointDefinition& WarpPointDef : Section->GetWarpPointDefinitions())
	{
		FContextualAnimWarpPoint WarpPoint;
		if (Bindings.CalculateWarpPoint(WarpPointDef, WarpPoint))
		{
			OutWarpPoints.Add(WarpPoint);

#if ENABLE_VISUAL_LOG
			if (FVisualLogger::IsRecording())
			{
				const FContextualAnimSceneBinding* PrimaryBinding = Bindings.GetPrimaryBinding();
				const AActor* VLogOwner = PrimaryBinding ? PrimaryBinding->GetActor() : nullptr;
				if (VLogOwner)
				{
					const FVector WarpLoc = WarpPoint.Transform.GetLocation();
					const FVector WarpFwd = WarpPoint.Transform.GetRotation().GetForwardVector();
					UE_VLOG_LOCATION(VLogOwner, LogContextualAnim, Log, WarpLoc, 12.f, FColor::Magenta, TEXT("WarpPt [%s]"), *WarpPoint.Name.ToString());
					UE_VLOG_ARROW(VLogOwner, LogContextualAnim, Log, WarpLoc, WarpLoc + WarpFwd * 35.f, FColor::Magenta, TEXT(""));
					UE_VLOG(VLogOwner, LogContextualAnim, Log, TEXT("CalcWarpPoint: %s Loc:%s Mode:%d Sect:%d Set:%d"),
						*WarpPoint.Name.ToString(), *WarpLoc.ToCompactString(), (int32)WarpPointDef.Mode, SectionIdx, AnimSetIdx);
				}
			}
#endif
		}
	}

	return OutWarpPoints.Num();
}

UContextualAnimSceneActorComponent::UContextualAnimSceneActorComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	SetIsReplicatedByDefault(true);
}

void UContextualAnimSceneActorComponent::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UContextualAnimSceneActorComponent* This = CastChecked<UContextualAnimSceneActorComponent>(InThis);
	This->Bindings.AddReferencedObjects(Collector);

	Super::AddReferencedObjects(This, Collector);
}

void UContextualAnimSceneActorComponent::GetLifetimeReplicatedProps(TArray< FLifetimeProperty >& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params;
	Params.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(UContextualAnimSceneActorComponent, RepBindings, Params);
	DOREPLIFETIME_WITH_PARAMS_FAST(UContextualAnimSceneActorComponent, RepLateJoinData, Params);
	DOREPLIFETIME_WITH_PARAMS_FAST(UContextualAnimSceneActorComponent, RepTransitionSingleActorData, Params);
	DOREPLIFETIME_WITH_PARAMS_FAST(UContextualAnimSceneActorComponent, RepTransitionData, Params);
}

void UContextualAnimSceneActorComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (ContextualAnimSceneActorComponentCVars::bLeaveSceneOnEndPlay && IsInActiveScene())
	{
		LeaveScene();
	}

	if (OwnerAnimInstance.IsValid())
	{
		OwnerAnimInstance->OnMontageBlendingOut.RemoveDynamic(this, &UContextualAnimSceneActorComponent::OnMontageBlendingOut);
		OwnerAnimInstance->OnPlayMontageNotifyBegin.RemoveDynamic(this, &UContextualAnimSceneActorComponent::OnPlayMontageNotifyBegin);
	}

	// Release any request-based preload state.
	GetWorld()->GetTimerManager().ClearTimer(PreloadReleaseTimerHandle);
	PreloadedAnimsHandle.Reset();
	PreloadRefCount = 0;

	Super::EndPlay(EndPlayReason);
}

bool UContextualAnimSceneActorComponent::IsOwnerLocallyControlled() const
{
	if (const APawn* OwnerPawn = Cast<APawn>(GetOwner()))
	{
		return OwnerPawn->IsLocallyControlled();
	}

	return false;
}

bool UContextualAnimSceneActorComponent::IsInActiveScene() const
{
	return (Bindings.IsValid() && Bindings.FindBindingByActor(GetOwner()) != nullptr);
}

void UContextualAnimSceneActorComponent::PlayAnimation_Internal(UAnimSequenceBase& Animation, float StartTime, float PlayRate)
{
	if (UAnimInstance* AnimInstance = UContextualAnimUtilities::TryGetAnimInstance(GetOwner()))
	{
		UE_LOGF(LogContextualAnim, Verbose, "%-21ls \t\tUContextualAnimSceneActorComponent::PlayAnimation_Internal Playing Animation. Actor: %ls Anim: %ls StartTime: %f PlayRate: %f",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *GetNameSafe(&Animation), StartTime, PlayRate);

		// Cache AnimInstance so we don't have to look for it in the bindings in subsequent uses.
		OwnerAnimInstance = AnimInstance;

		//@TODO: Add support for dynamic montage
		UAnimMontage* AnimMontage = Cast<UAnimMontage>(&Animation);

		// Keep track of this animation. Used as guarding mechanism in OnMontageBlendingOut to decide if is safe to leave the scene
		AnimsPlayed.Add(AnimMontage);

		AnimInstance->Montage_Play(AnimMontage, PlayRate, EMontagePlayReturnType::MontageLength, StartTime);

		AnimInstance->OnMontageBlendingOut.AddUniqueDynamic(this, &UContextualAnimSceneActorComponent::OnMontageBlendingOut);
		AnimInstance->OnPlayMontageNotifyBegin.AddUniqueDynamic(this, &UContextualAnimSceneActorComponent::OnPlayMontageNotifyBegin);
	}

	USkeletalMeshComponent* SkelMeshComp = UContextualAnimUtilities::TryGetSkeletalMeshComponent(GetOwner());
	if (SkelMeshComp && !SkelMeshComp->OnTickPose.IsBoundToObject(this))
	{
		SkelMeshComp->OnTickPose.AddUObject(this, &UContextualAnimSceneActorComponent::OnTickPose);
	}
}

void UContextualAnimSceneActorComponent::StopAnimation_Internal()
{
	if (UAnimInstance* AnimInstance = UContextualAnimUtilities::TryGetAnimInstance(GetOwner()))
	{
		OwnerAnimInstance = AnimInstance;
		AnimInstance->StopAllMontages(0.f);
	}
}

static bool HaveSameSectionLayout(const UAnimMontage& Leader, const UAnimMontage& Follower)
{
	if (Leader.CompositeSections.Num() != Follower.CompositeSections.Num())
	{
		return false;
	}

	for (int32 Idx = 0; Idx < Leader.CompositeSections.Num(); Idx++)
	{
		const FCompositeSection& LeaderSection = Leader.CompositeSections[Idx];
		const FCompositeSection& FollowerSection = Follower.CompositeSections[Idx];
		if (LeaderSection.SectionName != FollowerSection.SectionName || LeaderSection.NextSectionName != FollowerSection.NextSectionName)
		{
			return false;
		}
	}

	return true;
}

bool UContextualAnimSceneActorComponent::SyncMontageWithLeader()
{
	if (OwnerAnimInstance == nullptr)
	{
		return false;
	}

	FAnimMontageInstance* MontageInstance = OwnerAnimInstance->GetActiveMontageInstance();
	if (MontageInstance == nullptr)
	{
		return false;
	}

	const FContextualAnimSceneBinding* SyncLeader = Bindings.GetSyncLeader();

	// No leader, or we are the leader: nothing to sync.
	if (SyncLeader == nullptr || SyncLeader->GetActor() == GetOwner())
	{
		return true;
	}

	// Already following the leader.
	if (MontageInstance->GetMontageSyncLeader() != nullptr)
	{
		return true;
	}

	FAnimMontageInstance* LeaderMontageInstance = SyncLeader->GetAnimMontageInstance();
	const UAnimSequenceBase* AnimSequence = SyncLeader->GetAnimation();
	if (LeaderMontageInstance && LeaderMontageInstance->Montage == AnimSequence)
	{
		if (!HaveSameSectionLayout(*LeaderMontageInstance->Montage, *MontageInstance->Montage))
		{
			UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::SyncMontageWithLeader. Skipping sync, montages have different sections. Disable Sync Animations on the scene asset. Actor: %ls Montage: %ls Leader: %ls LeaderMontage: %ls Asset: %ls",
				*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *GetNameSafe(MontageInstance->Montage),
				*GetNameSafe(SyncLeader->GetActor()), *GetNameSafe(LeaderMontageInstance->Montage), *GetNameSafe(Bindings.GetSceneAsset()));
			return true;
		}

		UE_LOGF(LogContextualAnim, VeryVerbose, "%-21ls \t\tUContextualAnimSceneActorComponent::SyncMontageWithLeader Syncing Animation. Actor: %ls Leader: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *GetNameSafe(SyncLeader->GetActor()));

		MontageInstance->MontageSync_Follow(LeaderMontageInstance);
		return true;
	}

	return false;
}

void UContextualAnimSceneActorComponent::RequestPlayAnimation(const FContextualAnimSceneBinding& Binding, float StartTime, bool bSyncPlaybackTime, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	PendingPlay.bSet = true;
	PendingPlay.StartTime = StartTime;
	PendingPlay.bSyncPlaybackTime = bSyncPlaybackTime;
	PendingPlay.bApplyCatchUpPlayRate = bApplyCatchUpPlayRate && Binding.IsAnimationLoaded();
	PendingPlay.WarpPoints = WarpPoints;
	PendingPlay.ExternalWarpTargets = ExternalWarpTargets;

	if (!Binding.GetSoftAnimation().IsNull())
	{
		RequestAsyncAnimLoad(Binding);
	}

	TryPlayAnimation();
}

bool UContextualAnimSceneActorComponent::CanPlayAnimationNow(const FContextualAnimSceneBinding& Binding) const
{
	return true;
}

void UContextualAnimSceneActorComponent::TryPlayAnimation()
{
	if (!PendingPlay.bSet)
	{
		return;
	}

	FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner());
	if (Binding == nullptr)
	{
		return;
	}

	if (!CanPlayAnimationNow(*Binding))
	{
		return;
	}

	if (bAsyncAnimLoadPending)
	{
		return;
	}

	// Wait until every other actor's animation is loaded so everyone starts at the same time
	// FinishAsyncAnimLoad calls this function on every other actor, so whichever actor loads last releases the whole group.
	// @TODO: This is another case where a central manager could make this type of coordination cleaner.
	if (ContextualAnimSceneActorComponentCVars::MaxSyncedLoadWaitSeconds > 0.f
		&& !AreOtherActorsAnimLoaded() && !bWaitForOtherActorsAnimLoadTimedOut)
	{
		SetWaitForOtherActorsAnimLoadSafetyTimer();
		return;
	}

	ClearWaitForOtherActorsAnimLoadSafetyTimer();

	// If animations were overridden we need to recompute warp points and potentially alignment/IK targets tracks too,
	// since the asset's cached data no longer matches. Do it now that every animation is loaded
	if (Bindings.GetOverrideProvider() != nullptr)
	{
		Bindings.TryRecomputeWarpPointOverrides();

		// Only regenerate our own binding's tracks.
		if (FContextualAnimSceneBinding* OwnerBinding = Bindings.FindBindingByActor(GetOwner()))
		{
			Bindings.TryRecomputeAlignmentTrackForBinding(*OwnerBinding);

			// @TODO: Precomputed IK Target tracks should go away entirely in favor of runtime calculation for the current frame only.
			if (GetNetMode() != NM_DedicatedServer)
			{
				Bindings.TryRecomputeIKTargetTrackForBinding(*OwnerBinding);
			}
		}
	}

	PendingPlay.bSet = false;

	PlayAnimationAndUpdateWarpTargets(*Binding, PendingPlay.StartTime, PendingPlay.bSyncPlaybackTime, PendingPlay.bApplyCatchUpPlayRate, PendingPlay.WarpPoints, PendingPlay.ExternalWarpTargets);
}

bool UContextualAnimSceneActorComponent::AreOtherActorsAnimLoaded() const
{
	for (const FContextualAnimSceneBinding& Other : Bindings)
	{
		if (Other.GetActor() == GetOwner())
		{
			continue;
		}

		if (!Other.HasAnimation())
		{
			continue;
		}

		if (!Other.IsAnimationLoaded())
		{
			return false;
		}
	}

	return true;
}

void UContextualAnimSceneActorComponent::SetWaitForOtherActorsAnimLoadSafetyTimer()
{
	const float MaxWait = ContextualAnimSceneActorComponentCVars::MaxSyncedLoadWaitSeconds;
	if (MaxWait <= 0.f)
	{
		return;
	}

	FTimerManager& TimerManager = GetWorld()->GetTimerManager();
	if (TimerManager.IsTimerActive(WaitForOtherActorsAnimLoadSafetyTimerHandle))
	{
		return;
	}

	TimerManager.SetTimer(WaitForOtherActorsAnimLoadSafetyTimerHandle,
		FTimerDelegate::CreateWeakLambda(this, [this]() { OnWaitForOtherActorsAnimLoadTimeout(); }), MaxWait, false);
}

void UContextualAnimSceneActorComponent::ClearWaitForOtherActorsAnimLoadSafetyTimer()
{
	GetWorld()->GetTimerManager().ClearTimer(WaitForOtherActorsAnimLoadSafetyTimerHandle);
	bWaitForOtherActorsAnimLoadTimedOut = false;
}

void UContextualAnimSceneActorComponent::OnWaitForOtherActorsAnimLoadTimeout()
{
	UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::OnWaitForOtherActorsAnimLoadTimeout. Starting playback without waiting for all actors. Actor: %ls",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

	bWaitForOtherActorsAnimLoadTimedOut = true;
	TryPlayAnimation();
}

void UContextualAnimSceneActorComponent::PlayAnimationAndUpdateWarpTargets(const FContextualAnimSceneBinding& Binding, float StartTime, bool bSyncPlaybackTime, bool bInApplyCatchUpPlayRate, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	// Cache warp points and external warp targets so a rejected predicted transition can be reverted with them (see ClientRevertPredictedTransition).
	ActiveWarpPoints = WarpPoints;
	ActiveExternalWarpTargets = ExternalWarpTargets;

	UAnimSequenceBase* Animation = nullptr;

	if (Binding.IsAnimationLoaded() && !bAsyncAnimLoadPending)
	{
		Animation = Binding.GetAnimation_Ensured();
	}

#if ENABLE_VISUAL_LOG
	if (FVisualLogger::IsRecording())
	{
		UE_VLOG(GetOwner(), LogContextualAnim, Log, TEXT("PlayAnimAndUpdateWarp: Actor:%s Anim:%s Start:%.2f Sync:%d WarpPts:%d ExtTargets:%d Sect:%d Set:%d"),
			*GetNameSafe(GetOwner()), *GetNameSafe(Animation), StartTime, bSyncPlaybackTime ? 1 : 0,
			WarpPoints.Num(), ExternalWarpTargets.Num(), Binding.GetSectionIdx(), Binding.GetAnimSetIdx());
	}
#endif

	if (Animation)
	{
		const float PlayRate = bInApplyCatchUpPlayRate ? CalculatePredictionCatchUpPlayRate(Animation->GetPlayLength() - StartTime) : 1.f;

		// New playback resets the loop counter for OnMontageReachedEndDelegate
		LoopCounter = 0;

		PlayAnimation_Internal(*Animation, StartTime, PlayRate);

		// Reset safety timer for restoring move input.
		// LeaveScene should always fire, and that would take care of restoring inputs normally.
		// But being extra safe here and adding a timeout timer so even if for whatever reason leave scene doesn't fire, we don't block inputs forever
		// We update the time after playing an animation so we keep the timeout to the minimum.
		if (MoveInputBlockState == EMoveInputBlockState::Blocking)
		{
			ResetIgnoreMoveInputSafetyTimer(Animation->GetPlayLength() - StartTime);
		}

		if (bSyncPlaybackTime)
		{
			// If the leader isn't playing yet we will retry during tick pose.
			bSyncWithLeaderPending = !SyncMontageWithLeader();
		}
	}
	else
	{
		StopAnimation_Internal();
	}

	AddOrUpdateWarpTargets(Binding.GetSectionIdx(), Binding.GetAnimSetIdx(), WarpPoints, ExternalWarpTargets);
}

void UContextualAnimSceneActorComponent::RequestAsyncAnimLoad(const FContextualAnimSceneBinding& Binding)
{
	bAsyncAnimLoadPending = true;

	const uint32 Generation = ++AnimLoadGeneration;
	AnimLoadStartSeconds = FPlatformTime::Seconds();
	bAsyncAnimAlreadyLoaded = Binding.GetSoftAnimation().IsLoaded();
	const FSoftObjectPath SoftPath = Binding.GetSoftAnimation().ToSoftObjectPath();

	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::RequestAsyncAnimLoad Actor: %ls Anim: %ls AlreadyLoaded: %d",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *SoftPath.ToString(), bAsyncAnimAlreadyLoaded);

	// Call RequestAsyncLoad even if the animation is already loaded so we can get back a handle that prevents GC from collecting it mid interaction
	// We call OnAsyncAnimLoaded manually in this case instead of passing a delegate because StreamableManager can delay the callback one or more frames
	// (depending on s.StreamableDelegateDelayFrames) even if the asset is loaded
	if (bAsyncAnimAlreadyLoaded)
	{
		AnimLoadHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(SoftPath);
		OnAsyncAnimLoaded(Generation);
	}
	else
	{
		AnimLoadHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
			SoftPath, FStreamableDelegate::CreateWeakLambda(this, [this, Generation]() { OnAsyncAnimLoaded(Generation); }));
	}
}

void UContextualAnimSceneActorComponent::OnAsyncAnimLoaded(uint32 Generation)
{
	// Cache load time for debugging purposes. The debug delay below is excluded and logged separately.
	AnimLoadTimeMs = (FPlatformTime::Seconds() - AnimLoadStartSeconds) * 1000.0;

	// Debug delay for testing purposes: simulate longer load latency before finishing.
	float DebugDelay = ContextualAnimSceneActorComponentCVars::AsyncLoadAnimationDebugDelaySeconds;
	if (DebugDelay > 0.f)
	{
		GetWorld()->GetTimerManager().SetTimer(AnimLoadDebugTimerHandle,
			FTimerDelegate::CreateWeakLambda(this, [this, Generation]() { FinishAsyncAnimLoad(Generation); }), DebugDelay, false);
	}
	else
	{
		FinishAsyncAnimLoad(Generation);
	}
}

void UContextualAnimSceneActorComponent::FinishAsyncAnimLoad(uint32 Generation)
{
	// Discard if the scene ended or a newer load started while this one was in flight 
	// (AnimLoadGeneration is bumped on each request and on scene leave).
	if (Generation != AnimLoadGeneration)
	{
		return;
	}

	bAsyncAnimLoadPending = false;

	FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner());

	const UAnimSequenceBase* LoadedAnim = Binding ? Binding->GetSoftAnimation().Get() : nullptr;
	UE_LOGF(LogContextualAnim, Log, "%-21ls UContextualAnimSceneActorComponent::FinishAsyncAnimLoad. Actor: %ls Anim: %ls AlreadyLoaded: %ls LoadTime: %.2f ms (DebugDelay applied after: %.2f s)",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *GetNameSafe(LoadedAnim),
		bAsyncAnimAlreadyLoaded ? TEXT("YES") : TEXT("NO"), AnimLoadTimeMs, ContextualAnimSceneActorComponentCVars::AsyncLoadAnimationDebugDelaySeconds);

	TryPlayAnimation();

	// TryPlayAnimation waits for every other actor's animation to be loaded so everyone starts at the same time
	// Now that our animation is loaded, call TryPlayAnimation on every other actor too. If we were the last one, we release the group.
	// Copy the bindings because here an actor can synchronously blend out -> LeaveScene -> OtherActorLeftScene -> Bindings.RemoveActor, mutating the array we're iterating (same reason as LeaveSceneWithAllActors).
	// @TODO: This is another case where a central manager could make this type of coordination cleaner.
	FContextualAnimSceneBindings TempBindings = Bindings;
	for (const FContextualAnimSceneBinding& Other : TempBindings)
	{
		if (Other.GetActor() != GetOwner())
		{
			if (UContextualAnimSceneActorComponent* Comp = Other.GetSceneActorComponent())
			{
				Comp->TryPlayAnimation();
			}
		}
	}
}

void UContextualAnimSceneActorComponent::PrefetchAnimsFromAllSectionsIfNeeded(const FContextualAnimSceneBinding& Binding)
{
	const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset();
	if (Asset == nullptr)
	{
		return;
	}

	int32 SetScope = INDEX_NONE;
	const EContextualAnimLoadBehavior Behavior = Asset->GetLoadBehavior();
	if (Behavior == EContextualAnimLoadBehavior::AsyncPrefetchStartingSet)
	{
		SetScope = Binding.GetAnimSetIdx();
	}
	else if (Behavior != EContextualAnimLoadBehavior::AsyncPrefetchAllSets)
	{
		return;
	}

	TArray<FSoftObjectPath> Paths;
	Asset->GetAnimationPathsForRole(Bindings.GetRoleFromBinding(Binding), SetScope, Paths);
	if (Paths.Num() > 0)
	{
		AnimPrefetchHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
			Paths, FStreamableDelegate(), FStreamableManager::DefaultAsyncLoadPriority - 1);
	}
}

void UContextualAnimSceneActorComponent::RequestPreloadAnims()
{
	if (SceneAsset == nullptr)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::RequestPreloadAnims called with no SceneAsset. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return;
	}

	++PreloadRefCount;

	// A fresh request cancels any pending release.
	GetWorld()->GetTimerManager().ClearTimer(PreloadReleaseTimerHandle);

	// Preload animations if first requester and not already loaded 
	// (e.g. re-entering during the release grace period, where the handle is still held)
	if (PreloadRefCount == 1 && !PreloadedAnimsHandle.IsValid())
	{
		PreloadSceneAssetAnims();
	}
}

void UContextualAnimSceneActorComponent::ReleasePreloadedAnims()
{
	PreloadRefCount = FMath::Max(0, PreloadRefCount - 1);

	if (PreloadRefCount > 0)
	{
		return;
	}

	// Last request dropped. 
	// Release after a grace period so brief re-entry doesn't thrash the load.
	const float Delay = ContextualAnimSceneActorComponentCVars::PreloadReleaseDelaySeconds;
	if (Delay <= 0.f)
	{
		PreloadedAnimsHandle.Reset();
		return;
	}

	GetWorld()->GetTimerManager().SetTimer(PreloadReleaseTimerHandle,
		FTimerDelegate::CreateWeakLambda(this, [this]() { OnPreloadReleaseTimer(); }), Delay, false);
}

void UContextualAnimSceneActorComponent::PreloadSceneAssetAnims()
{
	check(SceneAsset); // Expected to be valid at this point

	// Gather every soft animation the asset can play and async load them
	TArray<FSoftObjectPath> Paths;
	SceneAsset->ForEachAnimTrack([&Paths](const FContextualAnimTrack& AnimTrack)
	{
		if (!AnimTrack.GetSoftAnimation().IsNull())
		{
			Paths.AddUnique(AnimTrack.GetSoftAnimation().ToSoftObjectPath());
		}
		return UE::ContextualAnim::EForEachResult::Continue;
	});

	if (Paths.Num() > 0)
	{
		PreloadedAnimsHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
			Paths, FStreamableDelegate(), FStreamableManager::DefaultAsyncLoadPriority - 1);

		UE_LOGF(LogContextualAnim, Verbose, "\t\t\t UContextualAnimSceneActorComponent::PreloadSceneAssetAnims Actor: %ls Paths: %d", 
			*GetNameSafe(GetOwner()), Paths.Num());
	}
}

void UContextualAnimSceneActorComponent::OnPreloadReleaseTimer()
{
	// A request may have arrived after this timer was scheduled.
	if (PreloadRefCount > 0)
	{
		return;
	}

	// Release handle preventing GC from collecting all the preloaded animations.
	PreloadedAnimsHandle.Reset();

	UE_LOGF(LogContextualAnim, Verbose, "\t\t\t UContextualAnimSceneActorComponent::OnPreloadReleaseTimer Released preloaded anims. Actor: %ls", *GetNameSafe(GetOwner()));
}

void UContextualAnimSceneActorComponent::UpdateMovementModeFromTrack(const FContextualAnimSceneBinding& Binding, const FContextualAnimTrack& AnimTrack)
{
	if (AnimTrack.bChangeMovementMode)
	{
		if (UCharacterMovementComponent* MovementComp = Binding.GetCharacterMovementComponent())
		{
			if (MovementComp->MovementMode != AnimTrack.MovementMode)
			{
				MovementComp->SetMovementMode(AnimTrack.MovementMode);
			}
		}
	}
}

void UContextualAnimSceneActorComponent::AddOrUpdateWarpTargets(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	// This is relevant only for character with motion warping comp
	ACharacter* CharacterOwner = Cast<ACharacter>(GetOwner());
	UMotionWarpingComponent* MotionWarpComp = CharacterOwner ? CharacterOwner->GetComponentByClass<UMotionWarpingComponent>() : nullptr;
	if (MotionWarpComp == nullptr)
	{
		return;
	}

	// Remove old warp targets to prevent actor from warping to a wrong location if calculating warp target for this interaction fails
	MotionWarpComp->RemoveAllWarpTargets();

	if (const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner()))
	{
		if (WarpPoints.Num() > 0)
		{
			const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset();
			if (Asset == nullptr)
			{
				UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::AddOrUpdateWarpTargets Invalid Scene Asset. Actor: %ls Bindings Id: %d Bindings Num: %d SectionIdx: %d AnimSetIdx: %d",
					*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), Bindings.GetID(), Bindings.Num(), SectionIdx, AnimSetIdx);
				return;
			}

			UAnimSequenceBase* AnimationSequence = Binding->GetAnimation();
			if (AnimationSequence == nullptr)
			{
				return;
			}

			for (const FContextualAnimWarpPoint& WarpPoint : WarpPoints)
			{
				if (WarpPoint.Name != NAME_None)
				{
					float StartTime, EndTime;
					UContextualAnimUtilities::GetStartAndEndTimeForWarpSection(AnimationSequence, WarpPoint.Name, StartTime, EndTime);
					const FTransform TransformRelativeToWarpPoint = Asset->GetAlignmentTransform(*Binding, Bindings, WarpPoint.Name, EndTime);
					const FTransform WarpTargetTransform = TransformRelativeToWarpPoint * WarpPoint.Transform;
					MotionWarpComp->AddOrUpdateWarpTargetFromTransform(WarpPoint.Name, WarpTargetTransform);
					WarpTargetNamesCache.AddUnique(WarpPoint.Name);

#if ENABLE_VISUAL_LOG
					if (FVisualLogger::IsRecording())
					{
						const FVector WarpPtLoc = WarpPoint.Transform.GetLocation();
						const FVector WarpTargetLoc = WarpTargetTransform.GetLocation();
						const FVector AlignLoc = TransformRelativeToWarpPoint.GetLocation();
						const FVector ActorLoc = GetOwner()->GetActorLocation();

						UE_VLOG_LOCATION(GetOwner(), LogContextualAnim, Log, WarpPtLoc, 12.f, FColor::Magenta, TEXT("%s (WarpPt)"), *WarpPoint.Name.ToString());
						UE_VLOG_LOCATION(GetOwner(), LogContextualAnim, Log, WarpTargetLoc, 12.f, FColor::Green, TEXT("%s (Target)"), *WarpPoint.Name.ToString());
						UE_VLOG_ARROW(GetOwner(), LogContextualAnim, Log, WarpTargetLoc, WarpTargetLoc + WarpTargetTransform.GetRotation().GetForwardVector() * 60.f, FColor::Green, TEXT("Fwd"));
						UE_VLOG_ARROW(GetOwner(), LogContextualAnim, Log, WarpTargetLoc, WarpTargetLoc + WarpTargetTransform.GetRotation().GetRightVector() * 30.f, FColor::Red, TEXT(""));
						UE_VLOG_ARROW(GetOwner(), LogContextualAnim, Log, ActorLoc, WarpTargetLoc, FColor::Yellow, TEXT("%s d=%.1f"), *WarpPoint.Name.ToString(), FVector::Dist(ActorLoc, WarpTargetLoc));
						UE_VLOG_ARROW(GetOwner(), LogContextualAnim, Log, WarpPtLoc, WarpTargetLoc, FColor::Cyan, TEXT("Align"));
						float MontagePos = -1.f;
						if (OwnerAnimInstance.IsValid())
						{
							if (const FAnimMontageInstance* MontageInst = OwnerAnimInstance->GetActiveMontageInstance())
							{
								MontagePos = MontageInst->GetPosition();
							}
						}
						UE_VLOG(GetOwner(), LogContextualAnim, Log, TEXT("CAS WarpTarget: %s WarpPt:%s Align:%s Target:%s Anim:%s WarpTime:[%.2f-%.2f] MontagePos:%.2f HasOverride:%d"),
							*WarpPoint.Name.ToString(), *WarpPtLoc.ToCompactString(), *AlignLoc.ToCompactString(), *WarpTargetLoc.ToCompactString(),
							*GetNameSafe(AnimationSequence), StartTime, EndTime, MontagePos, Bindings.GetOverrideProvider() != nullptr ? 1 : 0);
					}
#endif
				}
			}
		}

		const FName Role = Bindings.GetRoleFromBinding(*Binding);
		for (const FContextualAnimWarpTarget& WarpTarget : ExternalWarpTargets)
		{
			if (WarpTarget.Role == Role)
			{
				MotionWarpComp->AddOrUpdateWarpTargetFromTransform(WarpTarget.TargetName, FTransform(WarpTarget.TargetRotation, WarpTarget.TargetLocation));
				WarpTargetNamesCache.AddUnique(WarpTarget.TargetName);
			}
		}
	}
}

bool UContextualAnimSceneActorComponent::LateJoinContextualAnimScene(AActor* Actor, FName Role, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	if (!GetOwner()->HasAuthority())
	{
		return false;
	}

	if (!Bindings.IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::LateJoinContextualAnimScene Invalid Bindings", *UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()));
		return false;
	}

	// Redirect the request to the leader if needed. Technically this is not necessary but the idea here is that the leader of the interaction handles all the events for that interaction
	// E.g the leader tells other actors to play the animation.
	if (const FContextualAnimSceneBinding* Leader = Bindings.GetSyncLeader())
	{
		if (Leader->GetActor() != GetOwner())
		{
			if (UContextualAnimSceneActorComponent* Comp = Leader->GetSceneActorComponent())
			{
				return Comp->LateJoinContextualAnimScene(Actor, Role, ExternalWarpTargets);
			}
		}
	}

	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::LateJoinContextualAnimScene Owner: %ls Bindings Id: %d Asset: %ls. Requester: %ls Role: %ls",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), Bindings.GetID(), *GetNameSafe(Bindings.GetSceneAsset()), *GetNameSafe(Actor), *Role.ToString());

	// For now when late joining an scene always play animation from first section
	const int32 SectionIdx = 0;
	const int32 AnimSetIdx = 0;

	// Add actor to the bindings
	if (!IsValid(Actor) || !Bindings.BindActorToRole(*Actor, Role, SectionIdx, AnimSetIdx))
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::LateJoinContextualAnimScene Failed. Reason: Adding %ls to the bindings for role: %ls failed!",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(Actor), *Role.ToString());

		return false;
	}

	// Update the bindings on all the other actors too
	for (const FContextualAnimSceneBinding& OtherBinding : Bindings)
	{
		if (OtherBinding.GetActor() != GetOwner() && OtherBinding.GetActor() != Actor)
		{
			if (UContextualAnimSceneActorComponent* Comp = OtherBinding.GetSceneActorComponent())
			{
				Comp->Bindings.BindActorToRole(*Actor, Role, SectionIdx, AnimSetIdx);
			}
		}
	}

	TArray<FContextualAnimWarpPoint> WarpPoints;
	CalculateWarpPointsForBindings(Bindings, SectionIdx, AnimSetIdx, WarpPoints);

	// Play animation and set state on this new actor that is joining us
	if (const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(Actor))
	{
		if (UContextualAnimSceneActorComponent* Comp = Binding->GetSceneActorComponent())
		{
			Comp->LateJoinScene(Bindings, SectionIdx, AnimSetIdx, WarpPoints, ExternalWarpTargets);
		}
	}

	// Replicate late join event. See OnRep_LateJoinData
	RepLateJoinData.Actor = Actor;
	RepLateJoinData.Role = Role;
	RepLateJoinData.WarpPoints = MoveTemp(WarpPoints);
	RepLateJoinData.ExternalWarpTargets = ExternalWarpTargets;
	RepLateJoinData.IncrementRepCounter();
	MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepLateJoinData, this);
	GetOwner()->ForceNetUpdate();

	return true;
}

void UContextualAnimSceneActorComponent::LateJoinScene(const FContextualAnimSceneBindings& InBindings, int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	if (Bindings.IsValid())
	{
		UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::LateJoinScene Actor: %ls Bindings Id: %d Asset: %ls. Leaving current scene",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), Bindings.GetID(), *GetNameSafe(Bindings.GetSceneAsset()));

		LeaveScene();
	}

	if (!InBindings.FindBindingByActor(GetOwner()))
	{
		UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::LateJoinScene Can't find Actor: %ls in InBindings",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

		return;
	}

	Bindings = InBindings;

	FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner());
	check(Binding);

	const FName RoleName = Bindings.GetRoleFromBinding(*Binding);
	const FContextualAnimTrack* AnimTrack = Bindings.GetSceneAsset()->GetAnimTrack(SectionIdx, AnimSetIdx, RoleName);
	check(AnimTrack);

	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::LateJoinScene Actor: %ls Role: %ls Bindings Id: %d Asset: %ls",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *RoleName.ToString(), InBindings.GetID(), *GetNameSafe(InBindings.GetSceneAsset()));

	// Align the binding's section/set indices with the target track so GetSectionIdx()/GetAnimSetIdx() are reliable.
	Binding->SetAnimTrack(*AnimTrack);
	Bindings.UpdateBindingOverridesIfNeeded();

	RequestPlayAnimation(*Binding, 0.f, false, WarpPoints, ExternalWarpTargets);

	// Preload the animations from the other sections so they are (likely) loaded once the transition happens
	// Only happens if the SceneAsset's LoadBehavior is AsyncPrefetchStartingSet or AsyncPrefetchAllSets
	PrefetchAnimsFromAllSectionsIfNeeded(*Binding);

	SetCollisionState(*Binding);

	SetMovementState(*Binding, *AnimTrack);

	SetInputState(*Binding);

	OnLateJoinScene(*Binding, SectionIdx, AnimSetIdx);

	OnJoinedSceneDelegate.Broadcast(this);
}

void UContextualAnimSceneActorComponent::OnLateJoinScene(const FContextualAnimSceneBinding& Binding, int32 SectionIdx, int32 AnimSetIdx)
{
	// For derived classes to override.
}

void UContextualAnimSceneActorComponent::OnRep_LateJoinData()
{
	// This is received by the leader of the interaction on every remote client

	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::OnRep_LateJoinData Owner: %ls Bindings Id: %d Asset: %ls. Requester: %ls Role: %ls RepCounter: %d",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()),
		*GetNameSafe(GetOwner()), Bindings.GetID(), *GetNameSafe(Bindings.GetSceneAsset()), *GetNameSafe(RepLateJoinData.Actor.Get()), *RepLateJoinData.Role.ToString(), RepLateJoinData.RepCounter);

	if (!RepLateJoinData.IsValid())
	{
		return;
	}

	if (!Bindings.IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::OnRep_LateJoinData Invalid Bindings", *UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()));
		return;
	}

	AActor* Actor = RepLateJoinData.Actor.Get();
	if (Actor == nullptr)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::OnRep_LateJoinData Invalid Actor in RepLateJoinData", *UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()));
		return;
	}

	const FName Role = RepLateJoinData.Role;
	const int32 SectionIdx = 0;
	const int32 AnimSetIdx = 0;

	// Add actor to the bindings
	if (!IsValid(Actor) || !Bindings.BindActorToRole(*Actor, Role, SectionIdx, AnimSetIdx))
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::OnRep_LateJoinData Failed. Reason: Adding %ls to the bindings for role: %ls failed!",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(Actor), *Role.ToString());

		return;
	}

	// Update the bindings on all the other actors too
	for (const FContextualAnimSceneBinding& OtherBinding : Bindings)
	{
		if (OtherBinding.GetActor() != GetOwner() && OtherBinding.GetActor() != Actor)
		{
			if (UContextualAnimSceneActorComponent* Comp = OtherBinding.GetSceneActorComponent())
			{
				Comp->Bindings.BindActorToRole(*Actor, Role, SectionIdx, AnimSetIdx);
			}
		}
	}

	// Play animation and set state on this new actor that is joining us
	if (const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(Actor))
	{
		if (UContextualAnimSceneActorComponent* Comp = Binding->GetSceneActorComponent())
		{
			Comp->LateJoinScene(Bindings, SectionIdx, AnimSetIdx, RepLateJoinData.WarpPoints, RepLateJoinData.ExternalWarpTargets);
		}
	}
}

bool UContextualAnimSceneActorComponent::TransitionContextualAnimScene(FName SectionName, int32 AnimSetIdx, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	if (!ContextualAnimSceneActorComponentCVars::bAllowClientAuthoritativeRPCs && GetOwner()->GetLocalRole() == ROLE_AutonomousProxy)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::TransitionContextualAnimScene blocked: client-authoritative RPCs disabled. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return false;
	}

	if (const FContextualAnimSceneBinding* OwnerBinding = Bindings.FindBindingByActor(GetOwner()))
	{
		const ENetRole OwnerLocalRole = GetOwner()->GetLocalRole();
		const bool bIsLocallyPredicting = (OwnerLocalRole == ROLE_AutonomousProxy && ContextualAnimSceneActorComponentCVars::bLocalPrediction);
		if (OwnerLocalRole == ROLE_Authority || bIsLocallyPredicting)
		{
			const int32 SectionIdx = Bindings.GetSceneAsset()->GetSectionIndex(SectionName);
			if (SectionIdx == INDEX_NONE)
			{
				UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::TransitionContextualAnimScene. Invalid SectionName. Actor: %ls SectionName: %ls",
					*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *SectionName.ToString());

				return false;
			}

			UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::TransitionTo Actor: %ls SectionName: %ls",
				*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *SectionName.ToString());

			// Calculate WarpPoints
			// When locally predicted, we calculate warp points on the client and send them to the server. 
			// Server can validate and use them instead of calculate them independently, preventing potential de-sync due to server and clients being at slightly different positions
			TArray<FContextualAnimWarpPoint> WarpPoints;
			CalculateWarpPointsForBindings(Bindings, SectionIdx, AnimSetIdx, WarpPoints);

			// Local Client: Send RPC to server for replication
			if (OwnerLocalRole == ROLE_AutonomousProxy)
			{
				// Transition every actor in the interaction including us to the new section and set
				HandleTransitionEveryone(SectionIdx, AnimSetIdx, WarpPoints, ExternalWarpTargets);

				// @TODO: Prediction catch-up play rate assumes playback starts immediately. Warn for now.
				UE_CLOGF(OwnerBinding->HasAnimation() && !OwnerBinding->IsAnimationLoaded(), LogContextualAnim, Warning,
					"%-21ls UContextualAnimSceneActorComponent::TransitionContextualAnimScene Catch-up play rate not applied while the animation is async loading. Actor: %ls",
					*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

				// Send RPC to the server for replication to other clients
				ServerTransitionContextualAnimScene_WithPrediction(SectionName, AnimSetIdx, WarpPoints, ExternalWarpTargets);

				return true;
			}
			// Server: replicate to all remote clients
			else
			{
				// Transition every actor in the interaction including us to the new section and set
				HandleTransitionEveryone(SectionIdx, AnimSetIdx, WarpPoints, ExternalWarpTargets);

				// Replicate to remote clients with full bindings (includes overridden animations)
				RepTransitionData.Id = Bindings.GetID();
				RepTransitionData.Bindings = Bindings;
				RepTransitionData.bStopEveryone = false;
				RepTransitionData.bPredictedByOwner = false;
				RepTransitionData.WarpPoints = MoveTemp(WarpPoints);
				RepTransitionData.ExternalWarpTargets = ExternalWarpTargets;
				RepTransitionData.IncrementRepCounter();
				MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepTransitionData, this);
				GetOwner()->ForceNetUpdate();

				return true;
			}
		}
	}

	return false;
}

bool UContextualAnimSceneActorComponent::TransitionContextualAnimScene(FName SectionName, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	if (!Bindings.IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::TransitionContextualAnimScene Invalid Bindings", *UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()));
		return false;
	}

	const int32 SectionIdx = Bindings.GetSceneAsset()->GetSectionIndex(SectionName);
	if (SectionIdx == INDEX_NONE)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::TransitionContextualAnimScene. Invalid SectionName. Actor: %ls SectionName: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *SectionName.ToString());

		return false;
	}

	const int32 AnimSetIdx = Bindings.FindAnimSetForTransitionTo(SectionIdx);
	if (AnimSetIdx == INDEX_NONE)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::TransitionContextualAnimScene. Can't find AnimSet. Actor: %ls SectionName: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *SectionName.ToString());

		return false;
	}

	return TransitionContextualAnimScene(SectionName, AnimSetIdx, ExternalWarpTargets);
}

void UContextualAnimSceneActorComponent::HandleTransitionEveryone(int32 NewSectionIdx, int32 NewAnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	// Update all bindings to the new section and anim set
	Bindings.TransitionTo(NewSectionIdx, NewAnimSetIdx);

	// Apply animation overrides if a provider is available locally.
	// The override provider is NotReplicated, so this is a no-op on clients that don't have one set.
	// When the autonomous proxy does have a local override provider, this enables correct prediction.
	Bindings.UpdateBindingOverridesIfNeeded();

	// Delegate to the binding-based version for playback
	HandleTransitionEveryone(Bindings, WarpPoints, ExternalWarpTargets);
}

void UContextualAnimSceneActorComponent::HandleTransitionEveryone(const FContextualAnimSceneBindings& NewBindings, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	// Update and play new animation for the leader first
	HandleTransitionSelf(NewBindings, WarpPoints, ExternalWarpTargets);

	// And now the same for everyone else
	for (const FContextualAnimSceneBinding& Binding : Bindings)
	{
		if (Binding.GetActor() != GetOwner())
		{
			if (UContextualAnimSceneActorComponent* Comp = Binding.GetSceneActorComponent())
			{
				Comp->HandleTransitionSelf(NewBindings, WarpPoints, ExternalWarpTargets);
			}
		}
	}
}

void UContextualAnimSceneActorComponent::HandleTransitionSelf(const FContextualAnimSceneBindings& NewBindings, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	if (!Bindings.IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::HandleTransitionSelf Invalid Bindings. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return;
	}

	// Update all local bindings from the new set
	for (const FContextualAnimSceneBinding& NewBinding : NewBindings)
	{
		if (FContextualAnimSceneBinding* LocalBinding = Bindings.FindBindingByActor(NewBinding.GetActor()))
		{
			*LocalBinding = NewBinding;
		}
	}

	// Play animation for this actor
	if (const FContextualAnimSceneBinding* OwnerBinding = Bindings.FindBindingByActor(GetOwner()))
	{
		RequestPlayAnimation(*OwnerBinding, 0.f, Bindings.ShouldBindingSyncAnimation(*OwnerBinding), WarpPoints, ExternalWarpTargets);

#if ENABLE_VISUAL_LOG
	if (FVisualLogger::IsRecording())
	{
		UE_VLOG(GetOwner(), LogContextualAnim, Log, TEXT("HandleTransitionSelf: Actor:%s NewSect:%d NewSet:%d Anim:%s WarpPts:%d ExtTargets:%d"),
			*GetNameSafe(GetOwner()), OwnerBinding->GetCurrentSectionIndex(), OwnerBinding->GetAnimSetIdx(), *GetNameSafe(OwnerBinding->GetAnimation()), WarpPoints.Num(), ExternalWarpTargets.Num());
	}
#endif

		const FContextualAnimTrack& AnimTrack = Bindings.GetAnimTrackFromBinding(*OwnerBinding);
		UpdateMovementModeFromTrack(*OwnerBinding, AnimTrack);

		OnTransitionScene(*OwnerBinding, OwnerBinding->GetSectionIdx(), OwnerBinding->GetAnimSetIdx());
	}
}

void UContextualAnimSceneActorComponent::OnTransitionScene(const FContextualAnimSceneBinding& Binding, int32 NewSectionIdx, int32 NewAnimSetIdx)
{
	// For derived classes to override.
}

bool UContextualAnimSceneActorComponent::TransitionSingleActor(int32 SectionIdx, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	if (!Bindings.IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::TransitionSingleActor Invalid Bindings", *UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()));
		return false;
	}

	const int32 AnimSetIdx = Bindings.FindAnimSetForTransitionTo(SectionIdx);
	if (AnimSetIdx == INDEX_NONE)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::TransitionSingleActor. Can't find AnimSet. Actor: %ls SectionIdx: %d",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), SectionIdx);

		return false;
	}

	return TransitionSingleActor(SectionIdx, AnimSetIdx, ExternalWarpTargets);
}

bool UContextualAnimSceneActorComponent::TransitionSingleActor(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	if (!ContextualAnimSceneActorComponentCVars::bAllowClientAuthoritativeRPCs && GetOwner()->GetLocalRole() == ROLE_AutonomousProxy)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::TransitionSingleActor blocked: client-authoritative RPCs disabled. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return false;
	}

	if (FContextualAnimSceneBinding* OwnerBinding = Bindings.FindBindingByActor(GetOwner()))
	{
		const ENetRole OwnerLocalRole = GetOwner()->GetLocalRole();
		const bool bIsLocallyPredicting = (OwnerLocalRole == ROLE_AutonomousProxy && ContextualAnimSceneActorComponentCVars::bLocalPrediction);
		if (OwnerLocalRole == ROLE_Authority || bIsLocallyPredicting)
		{
			if (const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset())
			{
				const FContextualAnimTrack* AnimTrack = Asset->GetAnimTrack(SectionIdx, AnimSetIdx, Bindings.GetRoleFromBinding(*OwnerBinding));
				if (AnimTrack && AnimTrack->HasAnimation())
				{
					UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::TransitionSingleActor Actor: %ls SectionIdx: %d AnimSetIdx: %d",
						*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), SectionIdx, AnimSetIdx);

					OwnerBinding->SetAnimTrack(*AnimTrack);

					// @TODO: Prediction catch-up play rate assumes playback starts immediately. Warn for now.
					UE_CLOGF(bIsLocallyPredicting && OwnerBinding->HasAnimation() && !OwnerBinding->IsAnimationLoaded(), LogContextualAnim, Warning,
						"%-21ls UContextualAnimSceneActorComponent::TransitionSingleActor Catch-up play rate not applied while the animation is async loading. Actor: %ls",
						*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

					// Apply animation overrides if a provider is available locally.
					// The override provider is NotReplicated, so this is a no-op on clients that don't have one set.
					// When the autonomous proxy does have a local override provider, this enables correct prediction.
					Bindings.UpdateBindingOverridesIfNeeded();

					// Calculate WarpPoints
					// When locally predicted, we calculate warp points on the client and send them to the server.
					// Server can validate and use them instead of calculating them independently, preventing potential de-sync
					TArray<FContextualAnimWarpPoint> WarpPoints;
					CalculateWarpPointsForBindings(Bindings, SectionIdx, AnimSetIdx, WarpPoints);

					RequestPlayAnimation(*OwnerBinding, 0.f, false, WarpPoints, ExternalWarpTargets);
					UpdateMovementModeFromTrack(*OwnerBinding, *AnimTrack);
					OnTransitionSingleActor(*OwnerBinding, SectionIdx, AnimSetIdx);

					// Local Client: send RPC to server for replication
					if (OwnerLocalRole == ROLE_AutonomousProxy)
					{
						ServerTransitionSingleActor_WithPrediction(SectionIdx, AnimSetIdx, WarpPoints, ExternalWarpTargets);
					}
					// Server: replicate bindings to all remote clients (includes overridden animations)
					else
					{
						RepTransitionSingleActorData.Id = Bindings.GetID();
						RepTransitionSingleActorData.Bindings = Bindings;
						RepTransitionSingleActorData.bStopEveryone = false;
						RepTransitionSingleActorData.bPredictedByOwner = false;
						RepTransitionSingleActorData.WarpPoints = MoveTemp(WarpPoints);
						RepTransitionSingleActorData.ExternalWarpTargets = ExternalWarpTargets;
						RepTransitionSingleActorData.IncrementRepCounter();
						MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepTransitionSingleActorData, this);
						GetOwner()->ForceNetUpdate();
					}

					return true;
				}
			}
		}
	}

	return false;
}

void UContextualAnimSceneActorComponent::OnTransitionSingleActor(const FContextualAnimSceneBinding& Binding, int32 NewSectionIdx, int32 NewAnimSetIdx)
{
	// For derived classes to override.
}

void UContextualAnimSceneActorComponent::OnRep_RepTransitionSingleActor()
{
	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::OnRep_RepTransitionSingleActor Owner: %ls Id: %d RepCounter: %d Bindings Num: %d Current Bindings ID: %d",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()),
		RepTransitionSingleActorData.Id, RepTransitionSingleActorData.RepCounter, RepTransitionSingleActorData.Bindings.Num(), Bindings.IsValid() ? Bindings.GetID() : -1);

	if (!RepTransitionSingleActorData.IsValid())
	{
		return;
	}

	if (FContextualAnimSceneBinding* OwnerBinding = Bindings.FindBindingByActor(GetOwner()))
	{
		const FContextualAnimSceneBinding* RepBinding = RepTransitionSingleActorData.Bindings.FindBindingByActor(GetOwner());

		if (RepBinding && RepBinding->GetSectionIdx() != INDEX_NONE && RepBinding->GetAnimSetIdx() != INDEX_NONE)
		{
			// Check if the local client already predicted this single-actor transition.
			const bool bAlreadyPredicted = ContextualAnimSceneActorComponentCVars::bLocalPrediction
				&& IsOwnerLocallyControlled()
				&& RepTransitionSingleActorData.bPredictedByOwner
				&& OwnerBinding->GetSectionIdx() == RepBinding->GetSectionIdx()
				&& OwnerBinding->GetAnimSetIdx() == RepBinding->GetAnimSetIdx()
				&& OwnerBinding->GetSoftAnimation() == RepBinding->GetSoftAnimation();

			if (bAlreadyPredicted)
			{
				UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::OnRep_RepTransitionSingleActor Skipping transition (already predicted). Actor: %ls SectionIdx: %d AnimSetIdx: %d",
					*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), RepBinding->GetSectionIdx(), RepBinding->GetAnimSetIdx());
			}
			else
			{
				// Apply the replicated binding directly (includes overridden animations from the server)
				*OwnerBinding = *RepBinding;

				RequestPlayAnimation(*OwnerBinding, 0.f, false, RepTransitionSingleActorData.WarpPoints, RepTransitionSingleActorData.ExternalWarpTargets);

				const FContextualAnimTrack& AnimTrack = Bindings.GetAnimTrackFromBinding(*OwnerBinding);
				UpdateMovementModeFromTrack(*OwnerBinding, AnimTrack);

				OnTransitionSingleActor(*OwnerBinding, OwnerBinding->GetSectionIdx(), OwnerBinding->GetAnimSetIdx());
			}
		}
		else
		{
			// RepTransitionSingleActorData with invalid indices is replicated when the animation ends
			// In this case we don't want to tell everyone else to also leave the scene since there is very common for the initiator, 
			// specially if is player character, to end the animation earlier for responsiveness
			// It is more likely this will do nothing since we listen to montage end also on Simulated Proxies to 'predict' the end of the interaction.
			if (RepTransitionSingleActorData.Id == Bindings.GetID())
			{
				// Ensure that all other actors stop their animations if requested.
				if (RepTransitionSingleActorData.bStopEveryone)
				{
					// @TODO: We copy bindings other we would be iterating over an array that would change in size due to LeveScene() updates the other's actor bindings.
					// This should go away once we add the concept of a manager and keep bindings in a single place
					FContextualAnimSceneBindings TempBindings = Bindings;

					for (const FContextualAnimSceneBinding& OtherBinding : TempBindings)
					{
						if (OtherBinding.GetActor() != GetOwner())
						{
							if (UContextualAnimSceneActorComponent* Comp = OtherBinding.GetSceneActorComponent())
							{
								Comp->LeaveScene();
							}
						}
					}
				}

				LeaveScene();
			}
		}
	}
}

bool UContextualAnimSceneActorComponent::StartContextualAnimScene(const FContextualAnimSceneBindings& InBindings)
{
	return StartContextualAnimScene(InBindings, {});
}
	
bool UContextualAnimSceneActorComponent::LateJoinContextualAnimScene(AActor* Actor, FName Role)
{
	return LateJoinContextualAnimScene(Actor, Role, {});
}
	
bool UContextualAnimSceneActorComponent::TransitionContextualAnimScene(FName SectionName)
{
	return TransitionContextualAnimScene(SectionName, {});
}

bool UContextualAnimSceneActorComponent::TransitionContextualAnimSceneToSpecificSet(FName SectionName, int32 AnimSetIdx)
{
	return TransitionContextualAnimScene(SectionName, AnimSetIdx, {});
}
	
bool UContextualAnimSceneActorComponent::TransitionSingleActor(int32 SectionIdx, int32 AnimSetIdx)
{
	return TransitionSingleActor(SectionIdx, AnimSetIdx, {});
}

float UContextualAnimSceneActorComponent::FindIdealStartTime(const FContextualAnimSceneBindings& InBindings, const FContextualAnimSceneBinding& Binding, const TArray<FContextualAnimWarpPoint>& WarpPoints) const
{
	float IdealStartTime = 0.f;

	if (Binding.HasAnimation() && !Binding.IsAnimationLoaded())
	{
		// @TODO: FindIdealStartTime needs the animation loaded to sample its root motion. Warn for now.
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::FindIdealStartTime skipped: animation not loaded yet. Actor: %ls Asset: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *GetNameSafe(InBindings.GetSceneAsset()));
		return IdealStartTime;
	}

	const UContextualAnimSceneAsset* Asset = InBindings.GetSceneAsset();
	const UAnimSequenceBase* Animation = Binding.GetAnimation();
	if (Asset && Animation && WarpPoints.Num() > 0)
	{
		// Get the end time for the first warp section in the animation
		// This is our hard upper bound since we need to give some chance to motion warping to run
		float WarpStartTime, WarpEndTime;
		FName WarpTargetName = UContextualAnimUtilities::GetStartAndEndTimeForWarpSection(Animation, 0, WarpStartTime, WarpEndTime);

		// Find the warp point that matches the warp target name from the animation
		const FContextualAnimWarpPoint* WarpPoint = WarpPoints.FindByPredicate([WarpTargetName](const FContextualAnimWarpPoint& Item) { return Item.Name == WarpTargetName; });
		if (WarpPoint == nullptr)
		{
			UE_LOGF(LogContextualAnim, Verbose, "FindIdealStartTime: No warp point found for WarpTargetName: %ls Actor: %ls Animation: %ls",
				*WarpTargetName.ToString(), *GetNameSafe(GetOwner()), *GetNameSafe(Animation));
			return IdealStartTime;
		}

		// Early out if there is no enough room for motion warping to run
		const float MaxSearchTime = WarpEndTime - Asset->GetFindIdealStartTimeMargin();
		if (MaxSearchTime <= 0.f)
		{
			return IdealStartTime;
		}

		// Calculate where the animation expects the character to be at T=0 and at sync time, both relative to the warp point
		const FVector AnimStartLocation = Asset->GetAlignmentTransform(Binding, InBindings, WarpTargetName, 0.f).GetLocation();
		const FVector AnimSyncLocation = Asset->GetAlignmentTransform(Binding, InBindings, WarpTargetName, WarpEndTime).GetLocation();

		// Actor's actual position relative to the warp point
		const FVector ActorLocationRelative = GetOwner()->GetActorTransform().GetRelativeTransform(WarpPoint->Transform).GetLocation();

		// Distance from the start location to the warp target in the animation
		const float PerfectDistSq = FVector::DistSquared2D(AnimStartLocation, AnimSyncLocation);

		// Distance from where the actor actually is in game to the warp target
		const float ActualDistSq = FVector::DistSquared2D(ActorLocationRelative, AnimSyncLocation);

		// Actor is closer than the full authored approach distance. 
		// Find the time in the animation where the remaining distance to the target matches the actor's actual distance.
		if (ActualDistSq < PerfectDistSq)
		{
			const float SampleInterval = 1.f / 30.f;

			for (float Time = 0.f; Time <= MaxSearchTime; Time += SampleInterval)
			{
				const FVector FrameLocation = Asset->GetAlignmentTransform(Binding, InBindings, WarpPoint->Name, Time).GetLocation();
				const float FrameDistSq = FVector::DistSquared2D(FrameLocation, AnimSyncLocation);

				if (FrameDistSq <= ActualDistSq)
				{
					IdealStartTime = Time;
					break;
				}
			}
		}

		UE_LOGF(LogContextualAnim, Verbose, "IdealStartTime: %.3f (MaxSearch: %.3f) ActualDist: %.1f PerfectDist: %.1f Actor: %ls Animation: %ls AnimStartLoc: %ls AnimSyncLoc: %ls ActorLocRelative: %ls",
			IdealStartTime, MaxSearchTime, FMath::Sqrt(ActualDistSq), FMath::Sqrt(PerfectDistSq),
			*GetNameSafe(GetOwner()), *GetNameSafe(Animation), *AnimStartLocation.ToString(), *AnimSyncLocation.ToString(), *ActorLocationRelative.ToString());
	}

	return IdealStartTime;
}

bool UContextualAnimSceneActorComponent::StartContextualAnimScene(const FContextualAnimSceneBindings& InBindings, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	if (!ContextualAnimSceneActorComponentCVars::bAllowClientAuthoritativeRPCs && GetOwner()->GetLocalRole() == ROLE_AutonomousProxy)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::StartContextualAnimScene blocked: client-authoritative RPCs disabled. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return false;
	}

	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::StartContextualAnim Actor: %ls",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

#if ENABLE_VISUAL_LOG
	if (FVisualLogger::IsRecording())
	{
		const FContextualAnimSceneBinding* PrimaryBinding = InBindings.IsValid() ? InBindings.GetPrimaryBinding() : nullptr;
		UE_VLOG(GetOwner(), LogContextualAnim, Log, TEXT("StartContextualAnimScene: Asset:%s Bindings:%d HasOverride:%d NumExtWarpTargets:%d"),
			*GetNameSafe(InBindings.GetSceneAsset()), InBindings.Num(), InBindings.GetOverrideProvider() != nullptr ? 1 : 0, ExternalWarpTargets.Num());
		for (const FContextualAnimSceneBinding& Binding : InBindings)
		{
			UE_VLOG(GetOwner(), LogContextualAnim, Log, TEXT("  Binding: Actor:%s Role:%s Anim:%s Sect:%d Set:%d"),
				*GetNameSafe(Binding.GetActor()), *InBindings.GetRoleFromBinding(Binding).ToString(),
				*GetNameSafe(Binding.GetAnimation()), Binding.GetSectionIdx(), Binding.GetAnimSetIdx());
		}
	}
#endif

	const FContextualAnimSceneBinding* OwnerBinding = InBindings.FindBindingByActor(GetOwner());
	if (ensureAlways(OwnerBinding))
	{
		const ENetRole OwnerLocalRole = GetOwner()->GetLocalRole();
		const bool bIsLocallyPredicting = (OwnerLocalRole == ROLE_AutonomousProxy && ContextualAnimSceneActorComponentCVars::bLocalPrediction);
		if (OwnerLocalRole == ROLE_Authority || bIsLocallyPredicting)
		{
			// @TODO: Prediction catch-up play rate assumes playback starts immediately. Warn for now.
			UE_CLOGF(bIsLocallyPredicting && OwnerBinding->HasAnimation() && !OwnerBinding->IsAnimationLoaded(), LogContextualAnim, Warning,
				"%-21ls UContextualAnimSceneActorComponent::StartContextualAnimScene Catch-up play rate not applied while the animation is async loading. Actor: %ls",
				*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

			// Calculate WarpPoints
			// When locally predicted, we calculate warp points and ideal start time on the client and send them to the server.
			// Server can validate and use them instead of calculate them independently, preventing potential de-sync due to server and clients being at slightly different positions
			TArray<FContextualAnimWarpPoint> WarpPoints;
			CalculateWarpPointsForBindings(InBindings, OwnerBinding->GetSectionIdx(), OwnerBinding->GetAnimSetIdx(), WarpPoints);

			// Finds ideal start time based on the distance from the actor to the warp target in the animation and the actual distance in game.
			// Note this time is computed from the initiator's position and all other actors use the same value to stay in sync.
			float IdealStartTime = 0.f;
			const UContextualAnimSceneAsset* Asset = InBindings.GetSceneAsset();
			if (Asset && Asset->ShouldFindIdealAnimStartTime())
			{
				IdealStartTime = FindIdealStartTime(InBindings, *OwnerBinding, WarpPoints);
			}

			JoinScene(InBindings, WarpPoints, ExternalWarpTargets, IdealStartTime);

			for (const FContextualAnimSceneBinding& Binding : InBindings)
			{
				if (Binding.GetActor() != GetOwner())
				{
					if (UContextualAnimSceneActorComponent* Comp = Binding.GetSceneActorComponent())
					{
						Comp->JoinScene(InBindings, WarpPoints, ExternalWarpTargets, IdealStartTime);
					}
				}
			}

			// Local Client: Send RPC to server for replication
			if (OwnerLocalRole == ROLE_AutonomousProxy)
			{
				if (ACharacter* Character = Cast<ACharacter>(GetOwner()))
				{
					// Flush server moves that occurred before the start of the interaction so that the server receives the RPCs in the correct order
					if (UCharacterMovementComponent* CharMoveComp = Cast<UCharacterMovementComponent>(Character->GetMovementComponent()))
					{
						CharMoveComp->FlushServerMoves();
					}
				}

				// Send warp data, ideal start time, and override provider to server for validation and replication to other clients
				ServerStartContextualAnimScene_WithPrediction(InBindings, WarpPoints, ExternalWarpTargets, IdealStartTime, InBindings.GetOverrideProvider());
			}
			// Server: replicate to all remote clients
			else
			{
				RepBindings.Bindings = InBindings;
				RepBindings.WarpPoints = MoveTemp(WarpPoints);
				RepBindings.ExternalWarpTargets = ExternalWarpTargets;
				RepBindings.StartTime = IdealStartTime;
				RepBindings.IncrementRepCounter();

				MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepBindings, this);
				GetOwner()->ForceNetUpdate();
			}

			return true;
		}
		// Local client but prediction is disabled. Send RPC to server and wait for round-trip
		else if (OwnerLocalRole == ROLE_AutonomousProxy)
		{
			ServerStartContextualAnimScene(InBindings);
			return true;
		}
	}

	return false;
}

void UContextualAnimSceneActorComponent::ServerStartContextualAnimScene_Implementation(const FContextualAnimSceneBindings& InBindings)
{
	if (!ContextualAnimSceneActorComponentCVars::bAllowClientAuthoritativeRPCs)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerStartContextualAnimScene rejected: client-authoritative RPCs disabled. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return;
	}

	if (!ValidateClientBindingAnimations(InBindings, {}))
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerStartContextualAnimScene rejected: binding animations don't match the authoritative asset. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

		return;
	}

	StartContextualAnimScene(InBindings, {});
}

void UContextualAnimSceneActorComponent::ServerStartContextualAnimScene_WithPrediction_Implementation(const FContextualAnimSceneBindings& InBindings, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets, float IdealStartTime, const TScriptInterface<IContextualAnimOverrideInterface>& OverrideProvider)
{
	if (!ContextualAnimSceneActorComponentCVars::bAllowClientAuthoritativeRPCs)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerStartContextualAnimScene_WithPrediction rejected: client-authoritative RPCs disabled. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return;
	}

	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::ServerStartContextualAnimScene_WithPrediction Actor: %ls Bindings Id: %d",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), InBindings.GetID());

	if (!InBindings.IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerStartContextualAnimScene_WithPrediction rejected: Invalid Bindings. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

		ClientUndoPredictedContextualAnimScene();
		return;
	}

	const FContextualAnimSceneBinding* OwnerBinding = InBindings.FindBindingByActor(GetOwner());
	if (!OwnerBinding)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerStartContextualAnimScene_WithPrediction rejected: Can't find Owner in Bindings. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

		ClientUndoPredictedContextualAnimScene();
		return;
	}

	// Reject if the client's binding animations don't match what the authoritative asset (+ override provider) produce.
	if (!ValidateClientBindingAnimations(InBindings, OverrideProvider))
	{
		ClientUndoPredictedContextualAnimScene();
		return;
	}

	// Reject if the client's warp points deviate too far from the server-recomputed ones.
	if (!ValidateClientWarpPoints(InBindings, OwnerBinding->GetSectionIdx(), OwnerBinding->GetAnimSetIdx(), WarpPoints))
	{
		ClientUndoPredictedContextualAnimScene();
		return;
	}

	// @TODO: Prediction catch-up play rate assumes playback starts immediately. Warn for now.
	UE_CLOGF(OwnerBinding->HasAnimation() && !OwnerBinding->IsAnimationLoaded(), LogContextualAnim, Warning,
		"%-21ls UContextualAnimSceneActorComponent::ServerStartContextualAnimScene_WithPrediction Catch-up play rate not applied while the animation is async loading. Actor: %ls",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

	// Start scene on all server-side actors using client-provided data
	{
		TGuardValue<bool> GuardCatchUp(bApplyCatchUpPlayRate, true);
		JoinScene(InBindings, WarpPoints, ExternalWarpTargets, IdealStartTime);
	}

	for (const FContextualAnimSceneBinding& Binding : InBindings)
	{
		if (Binding.GetActor() != GetOwner())
		{
			if (UContextualAnimSceneActorComponent* Comp = Binding.GetSceneActorComponent())
			{
				Comp->JoinScene(InBindings, WarpPoints, ExternalWarpTargets, IdealStartTime);
			}
		}
	}

	// Store the override provider on the server so future server-initiated transitions can resolve overrides.
	// The provider is NotReplicated on bindings, so it doesn't survive RPC serialization.
	// SetOverrideProvider also calls UpdateBindingOverridesIfNeeded which regenerates alignment/IK tracks.
	if (OverrideProvider)
	{
		Bindings.SetOverrideProvider(OverrideProvider);

		for (const FContextualAnimSceneBinding& Binding : Bindings)
		{
			if (Binding.GetActor() != GetOwner())
			{
				if (UContextualAnimSceneActorComponent* Comp = Binding.GetSceneActorComponent())
				{
					Comp->Bindings.SetOverrideProvider(OverrideProvider);
				}
			}
		}
	}

	// Replicate to all clients (other remote clients will receive this via OnRep_Bindings)
	RepBindings.Bindings = Bindings;
	RepBindings.WarpPoints = WarpPoints;
	RepBindings.ExternalWarpTargets = ExternalWarpTargets;
	RepBindings.StartTime = IdealStartTime;
	RepBindings.IncrementRepCounter();
	MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepBindings, this);
	GetOwner()->ForceNetUpdate();
}

void UContextualAnimSceneActorComponent::ClientUndoPredictedContextualAnimScene_Implementation()
{
	UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ClientUndoPredictedContextualAnimScene Server rejected predicted scene. Actor: %ls",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

	if (IsInActiveScene())
	{
		LeaveSceneWithAllActors();
	}
}

void UContextualAnimSceneActorComponent::ClientRevertPredictedTransition_Implementation(const FContextualAnimSceneBindings& InBindings, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ClientRevertPredictedTransition Server rejected predicted transition. Reverting the scene to the server's bindings. Actor: %ls",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

	const FContextualAnimSceneBinding* OwnerBinding = Bindings.FindBindingByActor(GetOwner());
	const FContextualAnimSceneBinding* AuthBinding = InBindings.FindBindingByActor(GetOwner());
	if (OwnerBinding == nullptr || AuthBinding == nullptr)
	{
		return;
	}

	// Apply the server's authoritative bindings to the whole scene (same as OnRep_TransitionData).
	HandleTransitionEveryone(InBindings, WarpPoints, ExternalWarpTargets);
}

void UContextualAnimSceneActorComponent::ClientRevertPredictedSingleActorTransition_Implementation(const FContextualAnimSceneBindings& InBindings, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ClientRevertPredictedSingleActorTransition Server rejected predicted transition. Reverting the owner to the server's binding. Actor: %ls",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

	FContextualAnimSceneBinding* OwnerBinding = Bindings.FindBindingByActor(GetOwner());
	const FContextualAnimSceneBinding* AuthBinding = InBindings.FindBindingByActor(GetOwner());
	if (OwnerBinding == nullptr || AuthBinding == nullptr)
	{
		return;
	}

	// Apply the server's authoritative binding to the owner (same as OnRep_RepTransitionSingleActor).
	*OwnerBinding = *AuthBinding;

	RequestPlayAnimation(*OwnerBinding, 0.f, false, WarpPoints, ExternalWarpTargets);

	const FContextualAnimTrack& AnimTrack = Bindings.GetAnimTrackFromBinding(*OwnerBinding);
	UpdateMovementModeFromTrack(*OwnerBinding, AnimTrack);

	OnTransitionSingleActor(*OwnerBinding, OwnerBinding->GetSectionIdx(), OwnerBinding->GetAnimSetIdx());
}

void UContextualAnimSceneActorComponent::ServerTransitionContextualAnimScene_WithPrediction_Implementation(FName SectionName, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	if (!ContextualAnimSceneActorComponentCVars::bAllowClientAuthoritativeRPCs)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerTransitionContextualAnimScene_WithPrediction rejected: client-authoritative RPCs disabled. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return;
	}

	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::ServerTransitionContextualAnimScene_WithPrediction Actor: %ls SectionName: %ls AnimSetIdx: %d",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *SectionName.ToString(), AnimSetIdx);

	if (!Bindings.IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerTransitionContextualAnimScene_WithPrediction. Invalid Bindings. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

		// Server has no valid scene. Undo the predicted transition by leaving the scene.
		ClientUndoPredictedContextualAnimScene();
		return;
	}

	FContextualAnimSceneBinding* OwnerBinding = Bindings.FindBindingByActor(GetOwner());
	if (!OwnerBinding)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerTransitionContextualAnimScene_WithPrediction. Can't find Owner in Bindings. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

		// Owner isn't part of the server's scene. Undo the predicted transition by leaving the scene.
		ClientUndoPredictedContextualAnimScene();
		return;
	}

	const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset();
	const int32 SectionIdx = Asset ? Asset->GetSectionIndex(SectionName) : INDEX_NONE;
	if (SectionIdx == INDEX_NONE)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerTransitionContextualAnimScene_WithPrediction. Invalid SectionName. Actor: %ls SectionName: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *SectionName.ToString());

		// Scene + owner are valid but the requested transition is bad. Snap the client back to the server's current section.
		ClientRevertPredictedTransition(Bindings, ActiveWarpPoints, ActiveExternalWarpTargets);
		return;
	}

	// Reject if the client's warp points deviate too far from the server-recomputed ones for the new section.
	if (!ValidateClientWarpPoints(Bindings, SectionIdx, AnimSetIdx, WarpPoints))
	{
		ClientRevertPredictedTransition(Bindings, ActiveWarpPoints, ActiveExternalWarpTargets);
		return;
	}

	// The server has the override provider (received during predicted scene start).
	// HandleTransitionEveryone calls TransitionTo + UpdateBindingOverridesIfNeeded, which resolves overrides using the stored provider.
	{
		TGuardValue<bool> GuardCatchUp(bApplyCatchUpPlayRate, true);
		HandleTransitionEveryone(SectionIdx, AnimSetIdx, WarpPoints, ExternalWarpTargets);
	}

	// @TODO: Prediction catch-up play rate assumes playback starts immediately. Warn for now.
	UE_CLOGF(OwnerBinding->HasAnimation() && !OwnerBinding->IsAnimationLoaded(), LogContextualAnim, Warning,
		"%-21ls UContextualAnimSceneActorComponent::ServerTransitionContextualAnimScene_WithPrediction Catch-up play rate not applied while the animation is async loading. Actor: %ls",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

	// Replicate to all clients with full bindings (includes overridden animations)
	RepTransitionData.Id = Bindings.GetID();
	RepTransitionData.Bindings = Bindings;
	RepTransitionData.bStopEveryone = false;
	RepTransitionData.bPredictedByOwner = true;
	RepTransitionData.WarpPoints = WarpPoints;
	RepTransitionData.ExternalWarpTargets = ExternalWarpTargets;
	RepTransitionData.IncrementRepCounter();
	MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepTransitionData, this);
	GetOwner()->ForceNetUpdate();
}

void UContextualAnimSceneActorComponent::ServerTransitionSingleActor_WithPrediction_Implementation(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets)
{
	if (!ContextualAnimSceneActorComponentCVars::bAllowClientAuthoritativeRPCs)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerTransitionSingleActor_WithPrediction rejected: client-authoritative RPCs disabled. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return;
	}

	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::ServerTransitionSingleActor_WithPrediction Actor: %ls SectionIdx: %d AnimSetIdx: %d",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), SectionIdx, AnimSetIdx);

	if (!Bindings.IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerTransitionSingleActor_WithPrediction. Invalid Bindings. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

		// Server has no valid scene for this client. Undo the predicted transition by leaving the scene.
		ClientUndoPredictedContextualAnimScene();
		return;
	}

	FContextualAnimSceneBinding* OwnerBinding = Bindings.FindBindingByActor(GetOwner());
	if (!OwnerBinding)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerTransitionSingleActor_WithPrediction. Can't find Owner in Bindings. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

		// Owner isn't part of the server's scene. Undo the predicted transition by leaving the scene.
		ClientUndoPredictedContextualAnimScene();
		return;
	}

	const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset();
	const FContextualAnimTrack* AnimTrack = Asset ? Asset->GetAnimTrack(SectionIdx, AnimSetIdx, Bindings.GetRoleFromBinding(*OwnerBinding)) : nullptr;
	if (!AnimTrack || !AnimTrack->HasAnimation())
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerTransitionSingleActor_WithPrediction. Can't find valid AnimTrack. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

		// Scene + owner are valid but the requested transition is bad. Snap the owner back to the server's current section.
		ClientRevertPredictedSingleActorTransition(Bindings, ActiveWarpPoints, ActiveExternalWarpTargets);
		return;
	}

	// Reject if the client's warp points deviate too far from the server-recomputed ones for the new section.
	if (!ValidateClientWarpPoints(Bindings, SectionIdx, AnimSetIdx, WarpPoints))
	{
		ClientRevertPredictedSingleActorTransition(Bindings, ActiveWarpPoints, ActiveExternalWarpTargets);
		return;
	}

	// The server has the override provider (received during predicted scene start).
	// SetAnimTrack resets to the base animation, then UpdateBindingOverridesIfNeeded resolves the override using the stored provider.
	OwnerBinding->SetAnimTrack(*AnimTrack);
	Bindings.UpdateBindingOverridesIfNeeded();

	// @TODO: Prediction catch-up play rate assumes playback starts immediately. Warn for now.
	UE_CLOGF(OwnerBinding->HasAnimation() && !OwnerBinding->IsAnimationLoaded(), LogContextualAnim, Warning,
		"%-21ls UContextualAnimSceneActorComponent::ServerTransitionSingleActor_WithPrediction Catch-up play rate not applied while the animation is async loading. Actor: %ls",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

	{
		TGuardValue<bool> GuardCatchUp(bApplyCatchUpPlayRate, true);
		RequestPlayAnimation(*OwnerBinding, 0.f, false, WarpPoints, ExternalWarpTargets);
	}
	UpdateMovementModeFromTrack(*OwnerBinding, *AnimTrack);

	OnTransitionSingleActor(*OwnerBinding, SectionIdx, AnimSetIdx);

	// Replicate to all clients with full bindings (includes overridden animations)
	RepTransitionSingleActorData.Id = Bindings.GetID();
	RepTransitionSingleActorData.Bindings = Bindings;
	RepTransitionSingleActorData.bStopEveryone = false;
	RepTransitionSingleActorData.bPredictedByOwner = true;
	RepTransitionSingleActorData.WarpPoints = WarpPoints;
	RepTransitionSingleActorData.ExternalWarpTargets = ExternalWarpTargets;
	RepTransitionSingleActorData.IncrementRepCounter();
	MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepTransitionSingleActorData, this);
	GetOwner()->ForceNetUpdate();
}

void UContextualAnimSceneActorComponent::EarlyOutContextualAnimScene(bool bStopEveryone)
{
	if (!ContextualAnimSceneActorComponentCVars::bAllowClientAuthoritativeRPCs && GetOwner()->GetLocalRole() == ROLE_AutonomousProxy)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::EarlyOutContextualAnimScene blocked: client-authoritative RPCs disabled. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return;
	}

	if (const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner()))
	{
		const UAnimInstance* AnimInstance = Binding->GetAnimInstance();
		const UAnimMontage* ActiveMontage = AnimInstance ? AnimInstance->GetCurrentActiveMontage() : nullptr;
		UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::EarlyOutContextualAnimScene Actor: %ls ActiveMontage: %ls bStopEveryone: %d",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *GetNameSafe(ActiveMontage), bStopEveryone);

		if (Binding->GetAnimation() == ActiveMontage)
		{
			const uint8 BindingsId = Bindings.GetID();

			if (bStopEveryone)
			{
				LeaveSceneWithAllActors();
			}
			else
			{
				LeaveScene();
			}

			// If we are on the server, rep the event to stop animation on simulated proxies
			if (GetOwner()->HasAuthority())
			{
				RepTransitionSingleActorData.Id = BindingsId;
				RepTransitionSingleActorData.bStopEveryone = bStopEveryone;
				RepTransitionSingleActorData.bPredictedByOwner = false;
				RepTransitionSingleActorData.Bindings.Reset();
				RepTransitionSingleActorData.WarpPoints.Reset();
				RepTransitionSingleActorData.ExternalWarpTargets.Reset();
				RepTransitionSingleActorData.IncrementRepCounter();

				RepLateJoinData.Reset();
				RepTransitionData.Reset();
				RepBindings.Reset();

				MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepTransitionSingleActorData, this);
				MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepLateJoinData, this);
				MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepTransitionData, this);
				MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepBindings, this);

				GetOwner()->ForceNetUpdate();
			}
			// If local player, tell the server to stop the animation too
			else if (GetOwner()->GetLocalRole() == ROLE_AutonomousProxy)
			{
				ServerEarlyOutContextualAnimScene(bStopEveryone);
			}
		}
	}
}

void UContextualAnimSceneActorComponent::ServerEarlyOutContextualAnimScene_Implementation(bool bStopEveryone)
{
	if (!ContextualAnimSceneActorComponentCVars::bAllowClientAuthoritativeRPCs)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ServerEarlyOutContextualAnimScene rejected: client-authoritative RPCs disabled. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return;
	}

	EarlyOutContextualAnimScene(bStopEveryone);
}

void UContextualAnimSceneActorComponent::OnRep_TransitionData()
{
	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::OnRep_TransitionData Actor: %ls Bindings Num: %d RepCounter: %d",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), RepTransitionData.Bindings.Num(), RepTransitionData.RepCounter);

	if (!RepTransitionData.IsValid())
	{
		return;
	}

	if (!Bindings.IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::OnRep_TransitionData Actor: %ls Current bindings INVALID",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));

		return;
	}

	// Check if the local client already predicted this transition.
	// Compare the owner's current binding data against the replicated binding to detect if we already applied it locally.
	const FContextualAnimSceneBinding* OwnerBinding = Bindings.FindBindingByActor(GetOwner());
	const FContextualAnimSceneBinding* RepBinding = RepTransitionData.Bindings.FindBindingByActor(GetOwner());

	const bool bAlreadyPredicted = ContextualAnimSceneActorComponentCVars::bLocalPrediction
		&& IsOwnerLocallyControlled()
		&& RepTransitionData.bPredictedByOwner
		&& OwnerBinding && RepBinding
		&& OwnerBinding->GetSectionIdx() == RepBinding->GetSectionIdx()
		&& OwnerBinding->GetAnimSetIdx() == RepBinding->GetAnimSetIdx()
		&& OwnerBinding->GetSoftAnimation() == RepBinding->GetSoftAnimation();

	if (bAlreadyPredicted)
	{
		UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::OnRep_TransitionData Skipping transition (already predicted). Actor: %ls SectionIdx: %d AnimSetIdx: %d",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()),
			RepBinding->GetSectionIdx(), RepBinding->GetAnimSetIdx());
	}
	else
	{
		HandleTransitionEveryone(RepTransitionData.Bindings, RepTransitionData.WarpPoints, RepTransitionData.ExternalWarpTargets);
	}
}

void UContextualAnimSceneActorComponent::OnRep_Bindings()
{
	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::OnRep_Bindings Actor: %ls Rep Bindings Id: %d RepCounter: %d Num: %d Current Bindings Id: %d Num: %d",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), RepBindings.Bindings.GetID(), RepBindings.RepCounter, RepBindings.Bindings.Num(), Bindings.GetID(), Bindings.Num());

	if (!RepBindings.IsValid())
	{
		return;
	}

	// The owner of this component started an interaction on the server
	if (RepBindings.Bindings.IsValid())
	{
		// Locally Update the Binding Overrides, this may generate IK and ALignment Tracks if Needed
		RepBindings.Bindings.UpdateBindingOverridesIfNeeded();

		const FContextualAnimSceneBinding* OwnerBinding = RepBindings.Bindings.FindBindingByActor(GetOwner());
		if (ensureAlways(OwnerBinding))
		{
			// Check if the local client already predicted this scene start.
			// If so, we skip re-joining since the animation is already playing locally.
			const bool bAlreadyPredicted = ContextualAnimSceneActorComponentCVars::bLocalPrediction
				&& IsOwnerLocallyControlled()
				&& IsInActiveScene()
				&& Bindings.GetID() == RepBindings.Bindings.GetID();

			if (bAlreadyPredicted)
			{
				UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::OnRep_Bindings Skipping JoinScene (already predicted). Actor: %ls Bindings Id: %d",
					*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), RepBindings.Bindings.GetID());
			}
			else
			{
				// Join the scene (start playing animation, etc.)
				JoinScene(RepBindings.Bindings, RepBindings.WarpPoints, RepBindings.ExternalWarpTargets, RepBindings.StartTime);
			}

			// RepBindings is only replicated from the initiator of the action.
			// So now we have to tell everyone else involved in the interaction to join us
			for (const FContextualAnimSceneBinding& Binding : RepBindings.Bindings)
			{
				if (Binding.GetActor() != GetOwner())
				{
					UContextualAnimSceneActorComponent* Comp = Binding.GetSceneActorComponent();

					if (ensureMsgf(Comp, TEXT("%-21s UContextualAnimSceneActorComponent::OnRep_Bindings Actor: %s Current UContextualAnimSceneActorComponent INVALID"),
						*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(Binding.GetActor())))
					{
						// Skip if this actor is already in the predicted scene
						const bool bActorAlreadyInScene = bAlreadyPredicted
							&& Comp->IsInActiveScene()
							&& Comp->Bindings.GetID() == RepBindings.Bindings.GetID();

						if (!bActorAlreadyInScene)
						{
							Comp->JoinScene(RepBindings.Bindings, RepBindings.WarpPoints, RepBindings.ExternalWarpTargets, RepBindings.StartTime);
						}
					}
				}
			}
		}
	}
}

void UContextualAnimSceneActorComponent::SetIgnoreCollisionWithOtherActors(bool bValue) const
{
	const AActor* OwnerActor = GetOwner();

	for (const FContextualAnimSceneBinding& Binding : Bindings)
	{
		AActor* OtherActor = Binding.GetActor();
		if (OtherActor && OtherActor != OwnerActor)
		{
			SetIgnoreCollisionWithActor(*OtherActor, bValue);
		}
	}
}

void UContextualAnimSceneActorComponent::SetIgnoreCollisionWithActor(AActor& Actor, bool bValue) const
{
	if (UPrimitiveComponent* RootPrimitiveComponent = Cast<UPrimitiveComponent>(GetOwner()->GetRootComponent()))
	{
		RootPrimitiveComponent->IgnoreActorWhenMoving(&Actor, bValue);

		// MoveIgnoreActors is an array of hard references, so handle this actor receiving EndPlay (e.g. when it streams out)
		//  so we explicitly remove its reference, which unblocks it from being cleaned up by garbage collection
		if (bValue)
		{
			Actor.OnEndPlay.AddUniqueDynamic(const_cast<UContextualAnimSceneActorComponent*>(this), &UContextualAnimSceneActorComponent::OnIgnoredActorEndPlay);
		}
		else
		{
			Actor.OnEndPlay.RemoveDynamic(this, &UContextualAnimSceneActorComponent::OnIgnoredActorEndPlay);
		}
	}
}

void UContextualAnimSceneActorComponent::OnIgnoredActorEndPlay(AActor* InEndPlayActor, EEndPlayReason::Type EndPlayReason)
{
	AActor* OwnerActor = GetOwner();
	if (!OwnerActor)
	{
		return;
	}

	UPrimitiveComponent* RootPrimitiveComponent = Cast<UPrimitiveComponent>(OwnerActor->GetRootComponent());
	if (!RootPrimitiveComponent)
	{
		return;
	}

	// If we were ignoring an Actor and it was removed from Play, remove it from our MoveIgnoreActors list immediately 
	//  so that this hard reference to it doesn't block garbage collection, causing leaks
	RootPrimitiveComponent->IgnoreActorWhenMoving(InEndPlayActor, false);
}

void UContextualAnimSceneActorComponent::SetCollisionState(const FContextualAnimSceneBinding& Binding)
{
	if (const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset())
	{
		const TArray<FContextualAnimCollisionBehaviorParams>& CollisionBehaviorParams = Asset->GetCollisionBehaviors();
		for (const FContextualAnimCollisionBehaviorParams& CollisionBehaviorParam : CollisionBehaviorParams)
		{
			if (CollisionBehaviorParam.CollisionBehavior == EContextualAnimCollisionBehavior::IgnoreActorWhenMoving)
			{
				SetIgnoreCollisionWithOtherActors(true);
			}
			else if (CollisionBehaviorParam.CollisionBehavior == EContextualAnimCollisionBehavior::IgnoreChannels)
			{
				if (UPrimitiveComponent* RootPrimitiveComponent = Cast<UPrimitiveComponent>(GetOwner()->GetRootComponent()))
				{
					const TArray<TEnumAsByte<ECollisionChannel>>& ChannelsToIgnore = CollisionBehaviorParam.GetCollisionChannelsToIgnoreForRole(Bindings.GetRoleFromBinding(Binding));
					if (ChannelsToIgnore.Num() > 0)
					{
						CharacterPropertiesBackup.CollisionResponses.Reset(ChannelsToIgnore.Num());
						for (ECollisionChannel Channel : ChannelsToIgnore)
						{
							ECollisionResponse Response = RootPrimitiveComponent->GetCollisionResponseToChannel(Channel);
							CharacterPropertiesBackup.CollisionResponses.Add(MakeTuple(Channel, Response));

							RootPrimitiveComponent->SetCollisionResponseToChannel(Channel, ECR_Ignore);
						}
					}
				}
			}
			else if (CollisionBehaviorParam.CollisionBehavior == EContextualAnimCollisionBehavior::CollisionProfile)
			{
				if (UPrimitiveComponent* RootPrimitiveComponent = Cast<UPrimitiveComponent>(GetOwner()->GetRootComponent()))
				{
					CharacterPropertiesBackup.CollisionProfileResponses = RootPrimitiveComponent->GetCollisionResponseToChannels();
					RootPrimitiveComponent->SetCollisionProfileName(CollisionBehaviorParam.GetCollisionProfileNameForRole(Bindings.GetRoleFromBinding(Binding)).Name);
				}
			}
		}
	}
}

void UContextualAnimSceneActorComponent::RestoreCollisionState(const FContextualAnimSceneBinding& Binding)
{
	if (const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset())
	{
		const TArray<FContextualAnimCollisionBehaviorParams>& CollisionBehaviorParams = Asset->GetCollisionBehaviors();
		for (const FContextualAnimCollisionBehaviorParams& CollisionBehaviorParam : CollisionBehaviorParams)
		{
			if (CollisionBehaviorParam.CollisionBehavior == EContextualAnimCollisionBehavior::IgnoreActorWhenMoving)
			{
				SetIgnoreCollisionWithOtherActors(false);
			}
			else if (CollisionBehaviorParam.CollisionBehavior == EContextualAnimCollisionBehavior::IgnoreChannels)
			{
				if (UPrimitiveComponent* RootPrimitiveComponent = Cast<UPrimitiveComponent>(GetOwner()->GetRootComponent()))
				{
					for (const TTuple<ECollisionChannel, ECollisionResponse>& Response : CharacterPropertiesBackup.CollisionResponses)
					{
						RootPrimitiveComponent->SetCollisionResponseToChannel(Response.Get<0>(), Response.Get<1>());
					}

					CharacterPropertiesBackup.CollisionResponses.Reset();
				}
			}
			else if (CollisionBehaviorParam.CollisionBehavior == EContextualAnimCollisionBehavior::CollisionProfile)
			{
				if (UPrimitiveComponent* RootPrimitiveComponent = Cast<UPrimitiveComponent>(GetOwner()->GetRootComponent()))
				{
					if (CharacterPropertiesBackup.CollisionProfileResponses.IsSet())
					{
						RootPrimitiveComponent->SetCollisionResponseToChannels(CharacterPropertiesBackup.CollisionProfileResponses.GetValue());
						CharacterPropertiesBackup.CollisionProfileResponses.Reset();
					}
				}
			}
		}
	}
}

void UContextualAnimSceneActorComponent::OnJoinedScene(const FContextualAnimSceneBindings& InBindings)
{
	// This function will be removed
}

void UContextualAnimSceneActorComponent::OnLeftScene()
{
	// This function will be removed
}

void UContextualAnimSceneActorComponent::JoinScene(const FContextualAnimSceneBindings& InBindings, const TArray<FContextualAnimWarpPoint> WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets, float StartTime)
{
	if (Bindings.IsValid())
	{
		LeaveScene();
	}

	if (const FContextualAnimSceneBinding* Binding = InBindings.FindBindingByActor(GetOwner()))
	{
		UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::JoinScene Actor: %ls Role: %ls InBindings Id: %d Asset: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *InBindings.GetRoleFromBinding(*Binding).ToString(), InBindings.GetID(), *GetNameSafe(InBindings.GetSceneAsset()));

		AnimsPlayed.Reset();

		Bindings = InBindings;

		RequestPlayAnimation(*Binding, StartTime, Bindings.ShouldBindingSyncAnimation(*Binding), WarpPoints, ExternalWarpTargets);

		// Preload the animations from the other sections so they are (likely) loaded once the transition happens
		// Only happens if the SceneAsset's LoadBehavior is AsyncPrefetchStartingSet or AsyncPrefetchAllSets
		PrefetchAnimsFromAllSectionsIfNeeded(*Binding);

		SetCollisionState(*Binding);

		const FContextualAnimTrack& AnimTrack = Bindings.GetAnimTrackFromBinding(*Binding);
		SetMovementState(*Binding, AnimTrack);

		SetInputState(*Binding);

		OnJoinScene(*Binding);

		OnJoinedSceneDelegate.Broadcast(this);
	}
}

void UContextualAnimSceneActorComponent::OnJoinScene(const FContextualAnimSceneBinding& Binding)
{
	// For derived classes to override.
}

void UContextualAnimSceneActorComponent::LeaveScene()
{
	if (const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner()))
	{
		OnPreLeaveScene(*Binding);

		UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::LeaveScene Actor: %ls Role: %ls Current Bindings Id: %d Asset: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *Bindings.GetRoleFromBinding(*Binding).ToString(),
			Bindings.GetID(), *GetNameSafe(Bindings.GetSceneAsset()));

#if ENABLE_VISUAL_LOG
		if (FVisualLogger::IsRecording())
		{
			const FVector ActorLoc = GetOwner()->GetActorLocation();
			UE_VLOG_LOCATION(GetOwner(), LogContextualAnim, Log, ActorLoc, 8.f, FColor::Red, TEXT("LeaveScene"));
			UE_VLOG(GetOwner(), LogContextualAnim, Log, TEXT("LeaveScene: Actor:%s Role:%s Pos:%s Anim:%s Sect:%d Set:%d Asset:%s"),
				*GetNameSafe(GetOwner()), *Bindings.GetRoleFromBinding(*Binding).ToString(), *ActorLoc.ToCompactString(),
				*GetNameSafe(Binding->GetAnimation()), Binding->GetSectionIdx(), Binding->GetAnimSetIdx(), *GetNameSafe(Bindings.GetSceneAsset()));
		}
#endif

		if (OwnerAnimInstance.IsValid())
		{
			OwnerAnimInstance->OnMontageBlendingOut.RemoveDynamic(this, &UContextualAnimSceneActorComponent::OnMontageBlendingOut);
			OwnerAnimInstance->OnPlayMontageNotifyBegin.RemoveDynamic(this, &UContextualAnimSceneActorComponent::OnPlayMontageNotifyBegin);

			//@TODO: Add support for dynamic montage
			const UAnimMontage* AnimMontage = OwnerAnimInstance->GetCurrentActiveMontage();
			if (AnimMontage)
			{
				UE_LOGF(LogContextualAnim, VeryVerbose, "\t\t Stopping animation (%ls) from LeaveScene", *GetNameSafe(AnimMontage));
				OwnerAnimInstance->Montage_Stop(AnimMontage->GetDefaultBlendOutTime());
			}

			OwnerAnimInstance.Reset();
		}

		// Stop listening to TickPose if we were
		USkeletalMeshComponent* SkelMeshComp = Binding->GetSkeletalMeshComponent();
		if (SkelMeshComp && SkelMeshComp->OnTickPose.IsBoundToObject(this))
		{
			SkelMeshComp->OnTickPose.RemoveAll(this);
		}
		
		RestoreCollisionState(*Binding);

		RestoreMovementState(*Binding);

		RestoreInputState(*Binding);

		if (WarpTargetNamesCache.Num() > 0)
		{
			if (UMotionWarpingComponent* MotionWarpComp = Binding->GetMotionWarpingComponent())
			{
				MotionWarpComp->RemoveWarpTargets(WarpTargetNamesCache);
			}

			WarpTargetNamesCache.Reset();
		}

		IKTargets.Reset();

		// Notify the other actors in the interaction
		// @TODO: This should be refactored so only the leader of the interaction maintains the full bindings
		for (const FContextualAnimSceneBinding& OtherBinding : Bindings)
		{
			AActor* OwnerActor = GetOwner();
			if (OtherBinding.GetActor() != OwnerActor)
			{
				if (UContextualAnimSceneActorComponent* Comp = OtherBinding.GetSceneActorComponent())
				{
					Comp->OtherActorLeftScene(*OwnerActor);
				}
			}
		}

		OnLeaveScene(*Binding);

		AnimsPlayed.Reset();

		PendingPlay.bSet = false;
		ActiveWarpPoints.Reset();
		ActiveExternalWarpTargets.Reset();
		bAsyncAnimLoadPending = false;
		++AnimLoadGeneration;
		AnimLoadHandle.Reset();
		AnimPrefetchHandle.Reset();
		GetWorld()->GetTimerManager().ClearTimer(AnimLoadDebugTimerHandle);

		bSyncWithLeaderPending = false;
		ClearWaitForOtherActorsAnimLoadSafetyTimer();

		Bindings.Reset();

		OnLeftSceneDelegate.Broadcast(this);
	}
}

void UContextualAnimSceneActorComponent::LeaveSceneWithAllActors()
{
	// @TODO: We copy Bindings because calling LeaveScene() on other actors triggers OtherActorLeftScene back on us,
	// which calls Bindings.RemoveActor() and mutates the array we're iterating over.
	// This should go away once we add the concept of a scene manager that keeps bindings in a single place.
	FContextualAnimSceneBindings TempBindings = Bindings;

	for (const FContextualAnimSceneBinding& Binding : TempBindings)
	{
		if (Binding.GetActor() != GetOwner())
		{
			if (UContextualAnimSceneActorComponent* Comp = Binding.GetSceneActorComponent())
			{
				Comp->LeaveScene();
			}
		}
	}

	LeaveScene();
}

void UContextualAnimSceneActorComponent::OtherActorLeftScene(AActor& Actor)
{
	if (Bindings.IsValid())
	{
		if (const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset())
		{
			const TArray<FContextualAnimCollisionBehaviorParams>& CollisionBehaviorParams = Asset->GetCollisionBehaviors();
			for (const FContextualAnimCollisionBehaviorParams& CollisionBehaviorParam : CollisionBehaviorParams)
			{
				if (CollisionBehaviorParam.CollisionBehavior == EContextualAnimCollisionBehavior::IgnoreActorWhenMoving)
				{
					SetIgnoreCollisionWithActor(Actor, false);
				}
			}

			Bindings.RemoveActor(Actor);

			// Try to play animation again, in case we were waiting for the leaving actor's animation to load
			TryPlayAnimation();
		}
	}
}

void UContextualAnimSceneActorComponent::OnLeaveScene(const FContextualAnimSceneBinding& Binding)
{
	// For derived classes to override.
}

void UContextualAnimSceneActorComponent::SetMovementState(const FContextualAnimSceneBinding& Binding, const FContextualAnimTrack& AnimTrack)
{
	if (UCharacterMovementComponent* MovementComp = Binding.GetCharacterMovementComponent())
	{
		// Save movement state before the interaction starts so we can restore it when it ends
		CharacterPropertiesBackup.bSimulatePhysics = MovementComp->UpdatedPrimitive && MovementComp->UpdatedPrimitive->IsSimulatingPhysics();

		// Disable movement correction if needed
		if (const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset())
		{
			if (Asset->ShouldIgnoreClientMovementErrorChecksAndCorrection())
			{
				CharacterPropertiesBackup.bIgnoreClientMovementErrorChecksAndCorrection = MovementComp->bIgnoreClientMovementErrorChecksAndCorrection;
				CharacterPropertiesBackup.bClientIgnoreMovementCorrections = MovementComp->bClientIgnoreMovementCorrections;
				MovementComp->bIgnoreClientMovementErrorChecksAndCorrection = true;
				MovementComp->bClientIgnoreMovementCorrections = true;
			}

			if (Asset->ShouldDisableMovementReplicationForSimulatedProxy())
			{
				AActor* OwnerActor = GetOwner();
				if (OwnerActor && OwnerActor->HasAuthority() && OwnerActor->GetRemoteRole() == ROLE_SimulatedProxy)
				{
					CharacterPropertiesBackup.bReplicatingMovement = OwnerActor->IsReplicatingMovement();
					OwnerActor->SetReplicateMovement(false);
				}
			}
		}

		if (AnimTrack.bControlCharacterRotation)
		{
			CharacterPropertiesBackup.RotationProperties = FCharacterRotationProperties();
			CharacterPropertiesBackup.RotationProperties->bAllowPhysicsRotationDuringAnimRootMotion = MovementComp->bAllowPhysicsRotationDuringAnimRootMotion;
			CharacterPropertiesBackup.RotationProperties->bUseControllerDesiredRotation = MovementComp->bUseControllerDesiredRotation;
			CharacterPropertiesBackup.RotationProperties->bOrientRotationToMovement = MovementComp->bOrientRotationToMovement;
			
			// Prevent physics rotation. During the interaction we want to be fully root motion driven
			MovementComp->bAllowPhysicsRotationDuringAnimRootMotion = false;
			MovementComp->bUseControllerDesiredRotation = false;
			MovementComp->bOrientRotationToMovement = false;
		}
		else
		{
			CharacterPropertiesBackup.RotationProperties.Reset();
		}

		if (UPrimitiveComponent* const UpdatedPrimitive = MovementComp->UpdatedPrimitive)
		{
			UpdatedPrimitive->SetSimulatePhysics(false);
		}

		if (AnimTrack.bChangeMovementMode)
		{
			CharacterPropertiesBackup.MovementMode = MovementComp->MovementMode;
			CharacterPropertiesBackup.CustomMovementMode = MovementComp->CustomMovementMode;
			if (MovementComp->MovementMode != AnimTrack.MovementMode)
			{
				MovementComp->SetMovementMode(AnimTrack.MovementMode, AnimTrack.CustomMovementMode);
			}
		}
		else
		{
			CharacterPropertiesBackup.MovementMode.Reset();
			CharacterPropertiesBackup.CustomMovementMode = 0;
		}
	}
}

void UContextualAnimSceneActorComponent::RestoreMovementState(const FContextualAnimSceneBinding& Binding)
{
	// Restore movement state
	if (UCharacterMovementComponent* MovementComp = Binding.GetCharacterMovementComponent())
	{
		// Restore movement correction if needed
		if (const UContextualAnimSceneAsset* Asset = Bindings.GetSceneAsset())
		{
			if (Asset->ShouldIgnoreClientMovementErrorChecksAndCorrection())
			{
				MovementComp->bIgnoreClientMovementErrorChecksAndCorrection = CharacterPropertiesBackup.bIgnoreClientMovementErrorChecksAndCorrection;
				MovementComp->bClientIgnoreMovementCorrections = CharacterPropertiesBackup.bClientIgnoreMovementCorrections;
			}

			if (Asset->ShouldDisableMovementReplicationForSimulatedProxy())
			{
				AActor* OwnerActor = GetOwner();
				if (OwnerActor && OwnerActor->HasAuthority() && OwnerActor->GetRemoteRole() == ROLE_SimulatedProxy)
				{
					OwnerActor->SetReplicateMovement(CharacterPropertiesBackup.bReplicatingMovement);
				}
			}
		}

		if (CharacterPropertiesBackup.RotationProperties.IsSet())
		{
			MovementComp->bAllowPhysicsRotationDuringAnimRootMotion = CharacterPropertiesBackup.RotationProperties->bAllowPhysicsRotationDuringAnimRootMotion;
			MovementComp->bUseControllerDesiredRotation = CharacterPropertiesBackup.RotationProperties->bUseControllerDesiredRotation;
			MovementComp->bOrientRotationToMovement = CharacterPropertiesBackup.RotationProperties->bOrientRotationToMovement;
		}
		
		if (CharacterPropertiesBackup.MovementMode.IsSet())
		{
			if (
				(CharacterPropertiesBackup.MovementMode == MOVE_Walking || CharacterPropertiesBackup.MovementMode == MOVE_NavWalking) &&
				(MovementComp->GetGroundMovementMode() == MOVE_Walking || MovementComp->GetGroundMovementMode() == MOVE_NavWalking))
			{
				// This is mostly for AIs, we want to make sure to not override their ground movement mode if it changes while the anim is playing
				// @TODO: We should have a more robust mechanism around this to prevent the same problem with any of the movement properties that change during the interaction.
				MovementComp->SetMovementMode(MovementComp->GetGroundMovementMode(), CharacterPropertiesBackup.CustomMovementMode);
			}
			else if (*CharacterPropertiesBackup.MovementMode)
			{
				MovementComp->SetMovementMode(*CharacterPropertiesBackup.MovementMode, CharacterPropertiesBackup.CustomMovementMode);
			}
		}
		
		if (UPrimitiveComponent* const UpdatedPrimitive = MovementComp->UpdatedPrimitive)
		{
			UpdatedPrimitive->SetSimulatePhysics(CharacterPropertiesBackup.bSimulatePhysics);
		}
	}
}

void UContextualAnimSceneActorComponent::SetInputState(const FContextualAnimSceneBinding& Binding)
{
	if (ContextualAnimSceneActorComponentCVars::bIgnoreMoveInput)
	{
		if (Binding.HasAnimation())
		{
			SetIgnoreMoveInput(true);
			MoveInputBlockState = EMoveInputBlockState::Blocking;

			// We call SetInputState when the scene starts and at that point the animation may not be loaded yet
			// if that is the case use a conservative fallback. Once the animation loads and starts playing we update the timer
			const UAnimSequenceBase* Animation = Binding.GetAnimation();
			const float SafetyTime = Animation ? Animation->GetPlayLength() : ContextualAnimSceneActorComponentCVars::MaxSyncedLoadWaitSeconds;
			ResetIgnoreMoveInputSafetyTimer(SafetyTime);
		}
	}
}

void UContextualAnimSceneActorComponent::RestoreInputState(const FContextualAnimSceneBinding& Binding)
{
	if (MoveInputBlockState != EMoveInputBlockState::None)
	{
		if (MoveInputBlockState == EMoveInputBlockState::Blocking)
		{
			SetIgnoreMoveInput(false);
		}
		MoveInputBlockState = EMoveInputBlockState::None;

		if (UWorld* World = GetWorld())
		{
			if (World->GetTimerManager().IsTimerActive(IgnoreMoveInputSafetyTimerHandle))
			{
				World->GetTimerManager().ClearTimer(IgnoreMoveInputSafetyTimerHandle);
			}
		}
	}
}

void UContextualAnimSceneActorComponent::SetIgnoreMoveInput(bool bIgnore)
{
	if (ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		if (APlayerController* PC = Cast<APlayerController>(Character->GetController()))
		{
			PC->SetIgnoreMoveInput(bIgnore);
		}
	}
}

void UContextualAnimSceneActorComponent::ResetIgnoreMoveInputSafetyTimer(float Time)
{
	if (UWorld* World = GetWorld())
	{
		const float Timeout = Time + ContextualAnimSceneActorComponentCVars::IgnoreMoveInputSafetyTimeoutBuffer;
		World->GetTimerManager().SetTimer(
			IgnoreMoveInputSafetyTimerHandle,
			this,
			&UContextualAnimSceneActorComponent::ForceRestoreIgnoreMoveInput,
			Timeout,
			false);
	}
}

void UContextualAnimSceneActorComponent::ForceRestoreIgnoreMoveInput()
{
	UE_CLOGF(MoveInputBlockState != EMoveInputBlockState::None, LogContextualAnim, Warning,
		"ForceRestoreIgnoreMoveInput: Safety timeout fired for %ls. Forcing input restore. LeaveScene may not have fired.",
		*GetNameSafe(GetOwner()));

	if (const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner()))
	{
		RestoreInputState(*Binding);
	}
}

void UContextualAnimSceneActorComponent::OnEarlyOutWindowEntered()
{
	if (MoveInputBlockState == EMoveInputBlockState::Blocking)
	{
		SetIgnoreMoveInput(false);
		MoveInputBlockState = EMoveInputBlockState::TemporarilyAllowed;

		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(IgnoreMoveInputSafetyTimerHandle);
		}
	}
}

void UContextualAnimSceneActorComponent::OnEarlyOutWindowExited()
{
	if (MoveInputBlockState == EMoveInputBlockState::TemporarilyAllowed)
	{
		SetIgnoreMoveInput(true);
		MoveInputBlockState = EMoveInputBlockState::Blocking;

		if (UAnimInstance* AnimInstance = OwnerAnimInstance.Get())
		{
			if (UAnimMontage* Montage = AnimInstance->GetCurrentActiveMontage())
			{
				const float CurrentPosition = AnimInstance->Montage_GetPosition(Montage);
				const float PlayRate = AnimInstance->Montage_GetPlayRate(Montage);
				const float RemainingTime = (Montage->GetPlayLength() - CurrentPosition) / FMath::Max(PlayRate, SMALL_NUMBER);
				ResetIgnoreMoveInputSafetyTimer(RemainingTime);
			}
		}
	}
}

bool UContextualAnimSceneActorComponent::CanLeaveScene(const FContextualAnimSceneBinding& Binding)
{
	return true;
}

void UContextualAnimSceneActorComponent::OnPreLeaveScene(const FContextualAnimSceneBinding& Binding)
{
	// For derived classes to override.
}

void UContextualAnimSceneActorComponent::OnMontageBlendingOut(UAnimMontage* Montage, bool bInterrupted)
{
	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::OnMontageBlendingOut Actor: %ls Montage: %ls bInterrupted: %d",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *GetNameSafe(Montage), bInterrupted);

	if (const FContextualAnimSceneBinding* Binding = Bindings.FindBindingByActor(GetOwner()))
	{
		//We fire this delegate only when an anim that's part of the state tree plays so we can allow player to play montages during SO interactions (if the SO allows it).
		int32 NumAnimsRemoved = AnimsPlayed.RemoveSingleSwap(Montage);
		if (NumAnimsRemoved > 0)
		{
			OnMontageBlendingOutDelegate.Broadcast(this, Montage, bInterrupted);
		}

		if (AnimsPlayed.Num() > 0)
		{
			UE_LOGF(LogContextualAnim, Verbose, "%-21ls \tUContextualAnimSceneActorComponent::OnMontageBlendingOut AnimsPlayed Num: %d", *UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), AnimsPlayed.Num());
			return;
		}

		if (!CanLeaveScene(*Binding))
		{
			UE_LOGF(LogContextualAnim, Verbose, "%-21ls \tUContextualAnimSceneActorComponent::OnMontageBlendingOut CanLeaveScene FALSE", *UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()));
			return;
		}	

		const uint8 BindingsId = Bindings.GetID();

		// Stop animation, restore state etc.
		LeaveScene();

		if (GetOwner()->HasAuthority())
		{
			RepTransitionSingleActorData.Id = BindingsId;
			RepTransitionSingleActorData.bStopEveryone = false;
			RepTransitionSingleActorData.bPredictedByOwner = false;
			RepTransitionSingleActorData.Bindings.Reset();
			RepTransitionSingleActorData.WarpPoints.Reset();
			RepTransitionSingleActorData.ExternalWarpTargets.Reset();
			RepTransitionSingleActorData.IncrementRepCounter();

			RepLateJoinData.Reset();
			RepTransitionData.Reset();
			RepBindings.Reset();

			MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepTransitionSingleActorData, this);
			MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepLateJoinData, this);
			MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepTransitionData, this);
			MARK_PROPERTY_DIRTY_FROM_NAME(UContextualAnimSceneActorComponent, RepBindings, this);

			GetOwner()->ForceNetUpdate();
		}
	}
}

void UContextualAnimSceneActorComponent::OnPlayMontageNotifyBegin(FName NotifyName, const FBranchingPointNotifyPayload& BranchingPointNotifyPayload)
{
	UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimSceneActorComponent::OnNotifyBeginReceived Actor: %ls Animation: %ls NotifyName: %ls",
		*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()), *GetNameSafe(BranchingPointNotifyPayload.SequenceAsset), *NotifyName.ToString());

	OnPlayMontageNotifyBeginDelegate.Broadcast(this, NotifyName);

}

void UContextualAnimSceneActorComponent::OnTickPose(class USkinnedMeshComponent* SkinnedMeshComponent, float DeltaTime, bool bNeedsValidRootMotion)
{
	// Fire OnMontageReachedEndDelegate if needed.
	const FContextualAnimSceneBinding* BindingPtr = Bindings.IsValid() ? Bindings.FindBindingByActor(GetOwner()) : nullptr;
	const FAnimMontageInstance* MontageInstance = BindingPtr ? BindingPtr->GetAnimMontageInstance() : nullptr;
	if (MontageInstance && MontageInstance->Montage && MontageInstance->Montage == BindingPtr->GetAnimation())
	{
		const float MontagePos = MontageInstance->GetPosition();
		const FName NextSection = MontageInstance->GetNextSection();

		// EnableAutoBlendOut in the montage is set to false
		if (NextSection == NAME_None && MontageInstance->Montage->bEnableAutoBlendOut == false)
		{
			float StartTime = 0.f;
			float EndTime = 0.f;
			MontageInstance->Montage->GetSectionStartAndEndTime(MontageInstance->Montage->GetSectionIndex(MontageInstance->GetCurrentSection()), StartTime, EndTime);

			// Use LoopCounter in this case as a flag to ensure we fire OnMontageReachedEndDelegate only once
			if (LoopCounter == 0 && FMath::IsNearlyEqual(MontagePos, EndTime, UE_KINDA_SMALL_NUMBER)) 
			{
				OnMontageReachedEndDelegate.Broadcast(this, MontageInstance->Montage, 0);
				LoopCounter++;
			}
		}
		// Section in the montage is set to loop
		else if (NextSection == MontageInstance->GetCurrentSection())
		{
			if (MontagePos < MontageInstance->GetPreviousPosition())
			{
				LoopCounter++;
				OnMontageReachedEndDelegate.Broadcast(this, MontageInstance->Montage, LoopCounter);
			}
		}
	}

	// Retry establishing montage sync with the leader (the leader may not have been playing yet when we started).
	if (bSyncWithLeaderPending && SyncMontageWithLeader())
	{
		bSyncWithLeaderPending = false;
	}

	//@TODO: Check for LOD too to prevent this update if the actor is too far away
	if (GetNetMode() != NM_DedicatedServer)
	{
		UpdateIKTargets();
	}
}

void UContextualAnimSceneActorComponent::UpdateIKTargets()
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_ContextualAnim_UpdateIKTargets);

	IKTargets.Reset();

	if (!Bindings.IsValid())
	{
		return;
	}

	FContextualAnimSceneBinding* BindingPtr = Bindings.FindBindingByActor(GetOwner());

	// IK should only run once the full animation is loaded and playing for both self and target
	// Target's animation check is done few lines below
	if (BindingPtr == nullptr || !BindingPtr->IsAnimationLoaded())
	{
		return;
	}

	const FAnimMontageInstance* MontageInstance = BindingPtr->GetAnimMontageInstance();
	if(MontageInstance == nullptr)
	{
		return;
	}

	const TArray<FContextualAnimIKTargetDefinition>& IKTargetDefs = Bindings.GetIKTargetDefContainerFromBinding(*BindingPtr).IKTargetDefs;

	for (const FContextualAnimIKTargetDefinition& IKTargetDef : IKTargetDefs)
	{
		float Alpha = 0.f;

		const EContextualAnimIKTargetAlphaProvider AlphaProvider = Bindings.GetSceneAsset()->GetIKTargetParams().AlphaProvider;
		if (AlphaProvider == EContextualAnimIKTargetAlphaProvider::AnimNotifyState)
		{
			Alpha = UAnimNotifyState_IKWindow::GetIKAlphaValue(IKTargetDef.GoalName, MontageInstance);
		}
		else if (AlphaProvider == EContextualAnimIKTargetAlphaProvider::Curve)
		{
			if (const UAnimInstance* AnimInstance = BindingPtr->GetAnimInstance())
			{
				Alpha = AnimInstance->GetCurveValue(IKTargetDef.GoalName);
			}
		}
		else if (AlphaProvider == EContextualAnimIKTargetAlphaProvider::None)
		{
			Alpha = 1.f;
		}
		else
		{
			check(false); // Unreachable
		}

		// @TODO: IKTargetTransform will be off by 1 frame if we tick before target. 
		// Should we at least add an option to the SceneAsset to setup tick dependencies or should this be entirely up to the user?

		if (const FContextualAnimSceneBinding* TargetBinding = Bindings.FindBindingByRole(IKTargetDef.TargetRoleName))
		{
			// Do not update if the target actor should be playing and animation but its not yet. 
			// This could happen in multi player when the initiator start playing the animation locally

			const UAnimSequenceBase* TargetAnimation = TargetBinding->IsAnimationLoaded() ? TargetBinding->GetAnimation_Ensured() : nullptr;
			if (TargetAnimation)
			{
				//@TODO: Add support for dynamic montages
				const FAnimMontageInstance* TargetMontageInstance = TargetBinding->GetAnimMontageInstance();
				if (!TargetMontageInstance || TargetMontageInstance->Montage != TargetAnimation)
				{
					Alpha = 0.f;
				}
			}

			if (Alpha > 0.f)
			{
				if (const UMeshComponent* TargetMeshComp = UContextualAnimUtilities::TryGetMeshComponentWithSocket(TargetBinding->GetActor(), IKTargetDef.TargetBoneName))
				{
					if (IKTargetDef.Provider == EContextualAnimIKTargetProvider::Autogenerated)
					{
						const FTransform IKTargetParentTransform = TargetMeshComp->GetSocketTransform(IKTargetDef.TargetBoneName);

						const float Time = MontageInstance->GetPosition();
						const FTransform IKTargetTransform = Bindings.GetIKTargetTransformFromBinding(*BindingPtr, IKTargetDef.GoalName, Time) * IKTargetParentTransform;

						IKTargets.Add(FContextualAnimIKTarget(IKTargetDef.GoalName, IKTargetDef.BoneName, Alpha, IKTargetTransform));

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
						if (CVarContextualAnimIKDebug.GetValueOnGameThread() > 0)
						{
							const FColor Color = FColor::MakeRedToGreenColorFromScalar(Alpha);
							const float DrawDebugDuration = CVarContextualAnimIKDrawDebugLifetime.GetValueOnGameThread();
							DrawDebugLine(GetWorld(), IKTargetParentTransform.GetLocation(), IKTargetTransform.GetLocation(), Color, false, DrawDebugDuration, 0, 0.5f);
							DrawDebugCoordinateSystem(GetWorld(), IKTargetTransform.GetLocation(), IKTargetTransform.Rotator(), 10.f, false, DrawDebugDuration, 0, 0.5f);

							if (const USkeletalMeshComponent* SkelMesh = BindingPtr->GetSkeletalMeshComponent())
							{
								DrawDebugDirectionalArrow(GetWorld(), SkelMesh->GetSocketLocation(IKTargetDef.BoneName), IKTargetTransform.GetLocation(), 5.f, Color, false, DrawDebugDuration, 0, 0.5f);
							}
						}
#endif
					}
					else if (IKTargetDef.Provider == EContextualAnimIKTargetProvider::Bone)
					{
						const FTransform IKTargetTransform = TargetMeshComp->GetSocketTransform(IKTargetDef.TargetBoneName);

						IKTargets.Add(FContextualAnimIKTarget(IKTargetDef.GoalName, IKTargetDef.BoneName, Alpha, IKTargetTransform));

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
						if (CVarContextualAnimIKDebug.GetValueOnGameThread() > 0)
						{
							const FColor Color = FColor::MakeRedToGreenColorFromScalar(Alpha);
							const float DrawDebugDuration = CVarContextualAnimIKDrawDebugLifetime.GetValueOnGameThread();
							DrawDebugCoordinateSystem(GetWorld(), IKTargetTransform.GetLocation(), IKTargetTransform.Rotator(), 10.f, false, DrawDebugDuration, 0, 0.5f);

							if (const USkeletalMeshComponent* SkelMesh = BindingPtr->GetSkeletalMeshComponent())
							{
								DrawDebugDirectionalArrow(GetWorld(), SkelMesh->GetSocketLocation(IKTargetDef.BoneName), IKTargetTransform.GetLocation(), 5.f, Color, false, DrawDebugDuration, 0, 0.5f);
							}
						}
#endif
					}
				}
			}
		}
	}
}

void UContextualAnimSceneActorComponent::AddIKGoals_Implementation(TMap<FName, FIKRigGoal>& OutGoals)
{
	OutGoals.Reserve(IKTargets.Num());

	for(const FContextualAnimIKTarget& IKTarget : IKTargets)
	{
		FIKRigGoal Goal;
		Goal.Name = IKTarget.GoalName;
		Goal.Position = IKTarget.Transform.GetLocation();
		Goal.Rotation = IKTarget.Transform.Rotator();
		Goal.PositionAlpha = IKTarget.Alpha;
		Goal.RotationAlpha = IKTarget.Alpha;
		Goal.PositionSpace = EIKRigGoalSpace::World;
		Goal.RotationSpace = EIKRigGoalSpace::World;
		OutGoals.Add(Goal.Name, Goal);
	}
}

const FContextualAnimIKTarget& UContextualAnimSceneActorComponent::GetIKTargetByGoalName(FName GoalName) const
{
	const FContextualAnimIKTarget* IKTargetPtr = IKTargets.FindByPredicate([GoalName](const FContextualAnimIKTarget& IKTarget){
		return IKTarget.GoalName == GoalName;
	});

	return IKTargetPtr ? *IKTargetPtr : FContextualAnimIKTarget::InvalidIKTarget;
}

float UContextualAnimSceneActorComponent::CalculatePredictionCatchUpPlayRate(float RemainingAnimDuration) const
{
	if (!ContextualAnimSceneActorComponentCVars::bPredictionCatchUpPlayRate)
	{
		return 1.f;
	}

	if (RemainingAnimDuration <= UE_SMALL_NUMBER)
	{
		return 1.f;
	}

	const APawn* OwnerPawn = Cast<APawn>(GetOwner());
	const APlayerState* PS = OwnerPawn ? OwnerPawn->GetPlayerState() : nullptr;
	if (PS == nullptr)
	{
		return 1.f;
	}

	const float PingSeconds = PS->GetPingInMilliseconds() / 1000.f;
	if (PingSeconds <= UE_SMALL_NUMBER)
	{
		return 1.f;
	}

	const float AdjustedDuration = RemainingAnimDuration - PingSeconds;
	if (AdjustedDuration <= UE_SMALL_NUMBER)
	{
		// Lag exceeds animation duration, use max allowed rate
		return ContextualAnimSceneActorComponentCVars::MaxPredictionCatchUpPlayRate;
	}

	const float CatchUpRate = RemainingAnimDuration / AdjustedDuration;

	UE_LOGF(LogContextualAnim, Verbose, "CalculatePredictionCatchUpPlayRate: Rate: %.3f Ping: %.1fms RemainingDuration: %.3fs Actor: %ls",
		CatchUpRate, PingSeconds * 1000.f, RemainingAnimDuration, *GetNameSafe(GetOwner()));

	return FMath::Clamp(CatchUpRate, 1.f, ContextualAnimSceneActorComponentCVars::MaxPredictionCatchUpPlayRate);
}

bool UContextualAnimSceneActorComponent::ValidateClientBindingAnimations(const FContextualAnimSceneBindings& InBindings, const TScriptInterface<IContextualAnimOverrideInterface>& OverrideProvider) const
{
	const UContextualAnimSceneAsset* Asset = InBindings.GetSceneAsset();
	if (Asset == nullptr)
	{
		UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ValidateClientBindingAnimations rejected: bindings have no scene asset. Actor: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *GetNameSafe(GetOwner()));
		return false;
	}

	for (const FContextualAnimSceneBinding& Binding : InBindings)
	{
		const FName Role = InBindings.GetRoleFromBinding(Binding);
		const FContextualAnimTrack* AnimTrack = Asset->GetAnimTrack(Binding.GetSectionIdx(), Binding.GetAnimSetIdx(), Role);
		if (AnimTrack == nullptr)
		{
			UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ValidateClientBindingAnimations rejected: no anim track for Role '%ls' SectionIdx: %d AnimSetIdx: %d in the authoritative asset. Actor: %ls",
				*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *Role.ToString(), Binding.GetSectionIdx(), Binding.GetAnimSetIdx(), *GetNameSafe(GetOwner()));
			return false;
		}

		// Authoritative expected animation from the asset track, plus the override provider if any.
		// The provider writes into a throwaway OverrideData, we never call SetOverrideData, so nothing is mutated.
		FContextualAnimationOverrideData OverrideData(*AnimTrack);
		TSoftObjectPtr<UAnimSequenceBase> Expected = OverrideData.GetEffectiveSoftAnimation();
		if (OverrideProvider && OverrideProvider->GetCASAnimationDataOverride(Binding, InBindings, *AnimTrack, OverrideData))
		{
			Expected = OverrideData.GetEffectiveSoftAnimation();
		}

		if (Binding.GetSoftAnimation().ToSoftObjectPath() != Expected.ToSoftObjectPath())
		{
			UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ValidateClientBindingAnimations rejected: Role '%ls' animation '%ls' doesn't match the authoritative '%ls'. Actor: %ls",
				*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *Role.ToString(),
				*Binding.GetSoftAnimation().ToString(), *Expected.ToString(), *GetNameSafe(GetOwner()));
			return false;
		}
	}

	return true;
}

bool UContextualAnimSceneActorComponent::ValidateClientWarpPoints(const FContextualAnimSceneBindings& InBindings, int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& ClientWarpPoints) const
{
	const float MaxDist = ContextualAnimSceneActorComponentCVars::MaxWarpPointValidationDistance;
	if (MaxDist <= 0.f)
	{
		// Validation disabled.
		return true;
	}

	// Recompute the authoritative warp points from the actors' server positions and the asset's definitions.
	TArray<FContextualAnimWarpPoint> ServerWarpPoints;
	CalculateWarpPointsForBindings(InBindings, SectionIdx, AnimSetIdx, ServerWarpPoints);

	for (const FContextualAnimWarpPoint& ClientWarpPoint : ClientWarpPoints)
	{
		const FContextualAnimWarpPoint* ServerWarpPoint = ServerWarpPoints.FindByPredicate(
			[&ClientWarpPoint](const FContextualAnimWarpPoint& Item) { return Item.Name == ClientWarpPoint.Name; });

		if (ServerWarpPoint == nullptr)
		{
			UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ValidateClientWarpPoints rejected: client sent warp point '%ls' that the asset doesn't define for this section. Actor: %ls",
				*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *ClientWarpPoint.Name.ToString(), *GetNameSafe(GetOwner()));
			return false;
		}

		const float DeltaDist = FVector::Dist(ClientWarpPoint.Transform.GetLocation(), ServerWarpPoint->Transform.GetLocation());
		if (DeltaDist > MaxDist)
		{
			UE_LOGF(LogContextualAnim, Warning, "%-21ls UContextualAnimSceneActorComponent::ValidateClientWarpPoints rejected: warp point '%ls' deviates %.1f cm from the authoritative one (max %.1f cm). Actor: %ls",
				*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), GetOwner()->GetLocalRole()), *ClientWarpPoint.Name.ToString(), DeltaDist, MaxDist, *GetNameSafe(GetOwner()));
			return false;
		}
	}

	return true;
}