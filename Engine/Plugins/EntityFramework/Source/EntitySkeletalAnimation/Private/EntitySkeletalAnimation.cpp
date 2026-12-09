// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySkeletalAnimation.h"

#include "EngineLogs.h"
#include "EntityModifiersModule.h"
#include "EntitySkeleton.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "EntitySkeletalAnimation.gen.ipp"
#include "IEntitySkeletonModifierImplInterface.h"
#include "SceneGraph.has_skeletal_animation.gen.ipp"
#include "SceneGraph.skeletal_animation_base.gen.ipp"
#include "SceneGraph.skeletal_animation.gen.ipp"
#include "ISolarisModule.h"
#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"
#include "VerseModifierStack.h"
#include "Assets/AssetTypes.h"
#include "Factory/AnimGraphFactory.h"
#include "Module/AnimNextModule.h"
#include "UObject/UObjectIterator.h"
#include "EntityModifiersUtils.h"
#include "SimulationEntity.h"
#include "VerseEvent.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "Mass/EntityTimerFragment.h"
#include "Mass/MassUtils.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "UAF/EntityUAFSystemImpl.h"
#include "UAF/UAFAssetFactory.h"

DEFINE_LOG_CATEGORY(LogEntitySkeletalAnimation);

void UEntitySkeletalAnimationBase::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
}

void UEntitySkeletalAnimationBase::SetAnimContextMeshComponent(verse::mesh_component* InMeshComponent)
{
	AnimContextMeshComponent = InMeshComponent;
}

const FTransform& UEntitySkeletalAnimationBase::GetAnimContextTransform() const
{
	verse::mesh_component* MeshComponent = AnimContextMeshComponent.Get();
	if (const IPrimitiveComponent* PrimitiveComponent = MeshComponent != nullptr ? MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>() : nullptr)
	{
		CachedAnimContextTransform = PrimitiveComponent->GetTransform();
	}
	return CachedAnimContextTransform;
}

void UEntitySkeletalAnimationBase::OnRep_CurrentSeconds()
{
	bReplicatedCurrentSeconds = true;
	LazyCreate();
}

namespace verse
{

SKELETAL_ANIMATION_IMPL();

namespace SceneGraph
{

	TNonNullPtr<modifier_stack> MakeSkeletonModifierStack()
	{
		TNonNullPtr<modifier_stack> NewModifierStack = NewObject<modifier_stack>(GetInstantiationOuter(), NAME_None, GetInstantiationFlags());
		NewModifierStack->SetImplClass(UEntitySkeletonModifierStackImpl::StaticClass());
		return NewModifierStack;
	}

}

namespace SkeletalAnimation
{
	bool IsOutputObservable(TNonNullPtr<verse::modifier_stack> InModifierStack)
	{
		return IsOutputObservable(InModifierStack->GetWorld());
	}

	bool IsOutputObservable(const UWorld* InWorld)
	{
		// For now, we can avoid doing actual animation work on servers as neither users nor Verse can observe the output of animation
		return InWorld != nullptr && InWorld->GetNetMode() != NM_DedicatedServer;
	}
}

const IEntitySkeletonModifierImplInterface* skeletal_animation::GetImplForModifier(TInterfaceInstance<verse::modifier> InModifier)
{
	if (UEntityModifierBase* ModifierBase = Cast<UEntityModifierBase>(InModifier.GetObject().Get()))
	{
		return Cast<IEntitySkeletonModifierImplInterface>(ModifierBase->GetModifierImpl(skeleton::StaticClass()));
	}
	return nullptr;
}

const IEntitySkeletonModifierImplInterface* skeletal_animation::CacheModifierImpl(TObjectPtr<UStruct> InStructType) const
{
	// Avoid caching until we our asset has been replicated on the client.
	const TValueOrError<UObject*, EAssetError> AssetOrError = GetUEAsset();
	if (!AssetOrError.HasValue())
	{
		ensure(!GetWorld() || IsInNetworkedWorld());
		return nullptr;
	}
	// Use the asset class as our impl key
	return Cast<IEntitySkeletonModifierImplInterface>(EntityModifiers::GetModifierImpl(modifier::StaticClass(), InStructType, GetAsset()->GetClass()));
}

TValueOrError<UObject*, skeletal_animation::EAssetError> skeletal_animation::GetUEAsset() const
{
	if (InternalAsset->GetObject().IsInitialized())
	{
		TNonNullPtr<asset> VerseAsset = GetAsset();
		if (UObject* Asset = VerseAsset->GetSoftObjectPtr().Get())
		{
			return MakeValue(Asset);
		}
	}
	return MakeError(EAssetError::UnloadedAsset);
}

TNonNullPtr<asset> skeletal_animation::GetAsset() const
{
	return static_cast<asset*>(InternalAsset->GetObject().Get());
}

FUAFWeakSystemReference skeletal_animation::GetUAFSystem() const
{
	const FEntitySkeletonModifierSystemFragment* Fragment = GetMassFragment<FEntitySkeletonModifierSystemFragment>();
	return Fragment != nullptr ? FUAFWeakSystemReference(Fragment->System) : FUAFWeakSystemReference();
}

float skeletal_animation::GetPlayRate() const
{
	// TODO: This should be gleaned from the clock
	return 1.0;
}

float skeletal_animation::GetStartOffset() const
{
	// TODO: This should be gleaned from reflected params
	return 0.0;
}

bool skeletal_animation::TryCreateModifier()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::OnCreateModifier.", *verse::Modifiers::NetModeToString(this));

	UWorld* World = GetWorld();
	if (!ensure(World != nullptr))
	{
		return false;
	}

	// Standalone worlds (like e.g. the prefab editor) need to behave like servers too here
	const bool bIsServer = World->IsNetMode(NM_DedicatedServer) || World->IsNetMode(NM_Standalone);

	// Need to have our data loaded
	if (!RequestAssetLoad())
	{
		return false;
	}

	// Create our mass entity (via our implementation) now, before the replication checks below can bail out, so that
	// we have our fragments in place for the rest of this function
	if (!GetMassEntityHandle().IsValid())
	{
		if (const IEntitySkeletonModifierImplInterface* ImplInterface = GetImplForModifier(this))
		{
			ImplInterface->OnModifierCreate(this);
		}

		// Mass entity can fail to create here - e.g. if we are creating during world startup where the mass world subsystem is not yet created 
		if (!GetMassEntityHandle().IsValid())
		{
			return false;
		}
	}

	// On the server, we need dont need to wait for replication, and on clients we dont need replicated time if we are stable
	if (bIsServer || IsNameStableForNetworking())
	{
		CurrentSeconds.Time = 0.0;
		CurrentSeconds.Generation++;
		bReplicatedCurrentSeconds = true;
	}
	// Need to have replicated initial state if we are on a client & dynamic
	else if (IsInNetworkedWorld() && !bReplicatedCurrentSeconds)
	{
		return false;
	}

	// Register any events
	if (!bRegisteredPreFinishEvent)
	{
		if (FEntityTimerFragment* TimerFragment = GetMassFragment<FEntityTimerFragment>())
		{
			if (PreFinishEventTimeInternal.Get().IsSet())
			{
				TimerFragment->AddOrUpdateEvent(GET_FUNCTION_NAME_STRING_CHECKED(skeletal_animation, PreFinishEvent), PreFinishEventTimeInternal.Get().GetValue());
				bRegisteredPreFinishEvent = true;
			}
		}
	}

	if (!bPerformedInitialSetup)
	{
		if (bIsServer && AutoPlay.Get())
		{
			Play();
		}

		bPerformedInitialSetup = true;
	}

	// Our resources have changed, so any stack we are a member of needs reconciling
	InvalidateRelevancyTargets();

	return true;
}

void skeletal_animation::OnDestroyModifier()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::OnDestroyModifier.", *verse::Modifiers::NetModeToString(this));

	if (const IEntitySkeletonModifierImplInterface* ImplInterface = GetImplForModifier(this))
	{
		ImplInterface->OnModifierDestroy(this);
	}
}

void skeletal_animation::OnTimerEvent(FName InEventName)
{
	UWorld* World = GetWorld();
	if (World && (World->IsNetMode(NM_DedicatedServer) || World->IsNetMode(NM_Standalone)))
	{
		if (InEventName == GET_MEMBER_NAME_CHECKED(skeletal_animation, StopEvent))
		{
			if (event* Event = Cast<event>(StopEvent.Get().GetObject().Get()))
			{
				UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::OnTimerEvent: StopEvent.", *Modifiers::NetModeToString(this));
				Event->Signal(FVerseValue(verse::tuple<>{}));
			}
		}
		else if (InEventName == GET_FUNCTION_NAME_CHECKED(skeletal_animation, PreFinishEvent))
		{
			if (event* Event = Cast<event>(PreFinishEventInternal.Get().GetObject().Get()))
			{
				UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::OnTimerEvent: PreFinishEvent.", *Modifiers::NetModeToString(this));
				Event->Signal(FVerseValue(verse::tuple<>{}));
			}
		}
		else if (InEventName == IEntityTimerInterface::LoopEvent)
		{
			// We ignore loop events for now
		}
		else
		{
			ensureAlwaysMsgf(false, TEXT("skeletal_animation::OnTimerEvent: Unhandled event %s"), *InEventName.ToString());
		}
	}
}

bool skeletal_animation::RequestAssetLoad()
{
	// On the client, this may not have been replicated yet.
	if (!InternalAsset->GetObject().IsInitialized())
	{
		return false;
	}

	TNonNullPtr<verse::asset> VerseAsset = GetAsset();
	if (VerseAsset->GetSoftObjectPtr().IsLoaded())
	{
		// Already loaded, nothing to do
		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Asset already loaded.", *Modifiers::NetModeToString(this));
		return true;
	}
	
	if (AssetLoadHandle.IsValid())
	{
		// Request already in progress, nothing to do
		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Async load in progress", *Modifiers::NetModeToString(this));
		return false;
	}

	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Requesting async load", *Modifiers::NetModeToString(this));

	// Request asset to be loaded before we add to the stack
	AssetLoadHandle = VerseAsset->AsyncLoad(FStreamableDelegate::CreateWeakLambda(this, [this]()
	{
		TValueOrError<UObject*, skeletal_animation::EAssetError> AssetOrError = GetUEAsset();
		ensure(AssetOrError.HasValue());

		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Async load complete", *Modifiers::NetModeToString(this));

		AssetLoadHandle.Reset();

		LazyCreate();
	}));
	
	ensureAlways(AssetLoadHandle.IsValid() || (GetWorld() && GetWorld()->GetNetMode()==NM_Client));
	return false;
}

void skeletal_animation::Play()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::Play: %ls", *Modifiers::NetModeToString(this), *GetName());

	const bool bWasPlaying = (bool)bPlaying;
	if (!bWasPlaying)
	{
		bPlaying = true;
		IsPlaying.Set(true, this);

		LazyCreate();
		ProcessPlayPauseCurrentSeconds();
		
		if (event* Event = Cast<event>(PlayEvent.Get().GetObject().Get()))
		{
			Event->Signal(FVerseValue(verse::tuple<>{}));
		}
	}
}

void skeletal_animation::Pause()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::Pause: %ls", *Modifiers::NetModeToString(this), *GetName());

	const bool bWasPlaying = (bool)bPlaying;
	if (bWasPlaying)
	{
		bPlaying = false;
		IsPlaying.Set(false, this);

		LazyCreate();
		ProcessPlayPauseCurrentSeconds();

		if (event* Event = Cast<event>(PauseEvent.Get().GetObject().Get()))
		{
			Event->Signal(FVerseValue(verse::tuple<>{}));
		}
	}
}

void skeletal_animation::Stop()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::Stop: %ls", *Modifiers::NetModeToString(this), *GetName());

	const bool bWasPlaying = (bool)bPlaying;
	const double CurrentTime = GetSeconds();
	const bool bWasStopped = !bWasPlaying && CurrentTime == 0.0;
	if (!bWasStopped)
	{
		bPlaying = false;
		IsPlaying.Set(false, this);
		CurrentSeconds.Time = 0.0;
		CurrentSeconds.Generation++;

		LazyCreate();
		ProcessPlayPauseCurrentSeconds();

		if (event* Event = Cast<event>(StopEvent.Get().GetObject().Get()))
		{
			Event->Signal(FVerseValue(verse::tuple<>{}));
		}
	}
}

TOptional<TInterfaceInstance<verse::listenable>> skeletal_animation::PreFinishEvent(double Offset)
{
	// #jira SOL-9701: should `<native`> + `<decides>` methods have an `FDecidesContext` parameter? If so we wouldn't need this `Transact`.
	TIfNoRuntimeError<TOptional<double>> Result = FDecidesContext::Transact(
		[&](FDecidesContext DecidesContext) -> TOptional<TOptional<double>>
		{
			return GetDuration(FExecutionContext::GetActiveContext(), DecidesContext);
		});
	if (Result)
	{
		if (Result.GetValue().IsSet())
		{
			const double DefiniteDuration = Result.GetValue().GetValue();
			const double EventTime = DefiniteDuration - Offset;

			PreFinishEventTimeInternal.Set(TOptional<double>(EventTime), this);

			FMassEntityView MassEntityView = verse::Easing::MassUtils::GetEntityView(this, GetMassEntityHandle());
			if (MassEntityView.IsValid())
			{
				if (FEntityTimerFragment* TimerFragment = MassEntityView.GetFragmentDataPtr<FEntityTimerFragment>())
				{
					TimerFragment->AddOrUpdateEvent(GET_FUNCTION_NAME_STRING_CHECKED(skeletal_animation, PreFinishEvent), PreFinishEventTimeInternal.Get().GetValue());
					bRegisteredPreFinishEvent = true;
				}
			}

			return TOptional<TInterfaceInstance<verse::listenable>>(PreFinishEventInternal);
		}
	}
	return TOptional<TInterfaceInstance<verse::listenable>>();
}

double skeletal_animation::GetSeconds()
{
	FMassEntityView MassEntityView = verse::Easing::MassUtils::GetEntityView(this, GetMassEntityHandle());
	if (MassEntityView.IsValid())
	{
		if (FEntityTimerFragment* TimerFragment = MassEntityView.GetFragmentDataPtr<FEntityTimerFragment>())
		{
			return TimerFragment->CurrentTime;
		}
	}
	return 0.0;
}

void skeletal_animation::NativeConstructInternal()
{
	// Cache our impl so we dont need to look it up each time (and because it may be invalid at unbind time during GC)
	GetImplForModifier(this);

	HandleNativeConstructInternal();
}

void skeletal_animation::OnRep_InternalAsset()
{
	LazyCreate();
}

void skeletal_animation::SetProperty(verse::string const& InPropertyName, FVerseValue const& NewValue)
{
	const IEntitySkeletonModifierImplInterface* ImplInterface = GetImplForModifier(this);
	if (ImplInterface == nullptr)
	{
		return;
	}

	// Pass the resolved UE asset, not GetAsset() (the verse::asset wrapper)
	const TValueOrError<UObject*, EAssetError> AssetOrError = GetUEAsset();
	if (!AssetOrError.HasValue())
	{
		return;
	}

	ImplInterface->HandleSetPropertyFromVerse(this, InPropertyName, NewValue, AssetOrError.GetValue());
}

void skeletal_animation::OnRep_PlayCounter()
{
	const FPredictedBool::EPredictionState Prediction = bPlaying.OnServerValueChanged(PlayCounter.Get());
	if (VersePredicts().IsClientObject(this) && FPredictedBool::IsCorrect(Prediction))
	{
		return;
	}

	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::OnRep_PlayCounter: %ls", *Modifiers::NetModeToString(this), *GetName());

	LazyCreate();
	ProcessPlayPauseCurrentSeconds();
}

void skeletal_animation::ProcessPlayPauseCurrentSeconds()
{
	if (!VersePredicts().IsClientObject(this))
	{
		PlayCounter = bPlaying.GetEpoch();
	}

	if (bPlaying)
	{
		if (const IEntitySkeletonModifierImplInterface* ImplInterface = GetImplForModifier(this))
		{
			UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::ProcessPlayPauseStop:Play: %ls", *Modifiers::NetModeToString(this), *GetName());
			ImplInterface->HandlePlay(this);
		}
	}
	else
	{
		if (const IEntitySkeletonModifierImplInterface* ImplInterface = GetImplForModifier(this))
		{
			UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::ProcessPlayPauseStop:Pause: %ls", *Modifiers::NetModeToString(this), *GetName());
			ImplInterface->HandlePause(this);
		}
	}

	if (ProcessedCurrentSecondsGeneration != CurrentSeconds.Generation)
	{
		if (const IEntitySkeletonModifierImplInterface* ImplInterface = GetImplForModifier(this))
		{
			UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::ProcessPlayPauseStop:SetCurrentTime: %ls", *Modifiers::NetModeToString(this), *GetName());
			ImplInterface->HandleSetCurrentTime(this, CurrentSeconds.Time);
		}

		ProcessedCurrentSecondsGeneration = CurrentSeconds.Generation;
	}
}

}
