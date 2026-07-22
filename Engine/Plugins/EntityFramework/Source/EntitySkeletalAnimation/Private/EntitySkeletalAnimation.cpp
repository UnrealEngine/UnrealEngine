// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySkeletalAnimation.h"

#include "EngineLogs.h"
#include "EntitySkeleton.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "EntitySkeletalAnimation.gen.ipp"
#include "IEntitySkeletonModifierImplInterface.h"
#include "SceneGraph.has_skeletal_animation.gen.ipp"
#include "SceneGraph.skeletal_animation_base.gen.ipp"
#include "SceneGraph.skeletal_animation.gen.ipp"
#include "ISolarisModule.h"
#include "MeshEntityComponent.h"
#include "VerseModifierStack.h"
#include "Assets/AssetTypes.h"
#include "Factory/AnimGraphFactory.h"
#include "Module/AnimNextModule.h"
#include "UObject/UObjectIterator.h"
#include "EntityModifiersUtils.h"
#include "EntitySkeletonModifierUAFContextData.h"
#include "SimulationEntity.h"
#include "VerseEvent.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Mass/EntityTimerFragment.h"
#include "Mass/MassUtils.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "ModifierStack/LayerStackTrait.h"
#include "UAF/UAFAssetFactory.h"

DEFINE_LOG_CATEGORY(LogEntitySkeletalAnimation);

void UEntitySkeletalAnimationBase::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UEntitySkeletalAnimationBase* This = static_cast<UEntitySkeletalAnimationBase*>(InThis);

	Super::AddReferencedObjects(InThis, Collector);

	This->GraphReference.AddReferencedObjects(Collector);
}

void UEntitySkeletalAnimationBase::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
}

void UEntitySkeletalAnimationBase::SetUAFData(UE::UAF::FAnimGraphReference&& InGraphReference)
{
	GraphReference = MoveTemp(InGraphReference);
	UAFLayerStackElement = MakeShared<FUAFLayerStackElement>();
	UAFLayerStackElement->ElementDesc.Asset = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset>(this);
	UAFLayerStackElement->ElementDesc.WeakGraphReference = UE::UAF::FWeakAnimGraphReference(GraphReference);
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
		// For now, we can avoid doing actual animation work on servers as neither users nor Verse can observe the output of animation
		if (const UWorld* World = InModifierStack->GetWorld())
		{
			return World->GetNetMode() != NM_DedicatedServer;
		}

		return false;
	}

	namespace Private
	{
		// Global map of asset class path -> modifier implementations
		static TMap<FTopLevelAssetPath, const IEntitySkeletonModifierImplInterface*> GImplMap;
	}
}

void skeletal_animation::RegisterTypes()
{
	SkeletalAnimation::Private::GImplMap.Reset();
	for (TObjectIterator<UClass> It; It; ++It)
	{
		const UClass* Class = *It;
		if (Class->ImplementsInterface(UEntitySkeletonModifierImplInterface::StaticClass()))
		{
			if (!Class->HasAnyClassFlags(CLASS_Abstract))
			{
				IEntitySkeletonModifierImplInterface* SkeletonModifierImpl = Cast<IEntitySkeletonModifierImplInterface>(Class->GetDefaultObject());
				check(SkeletonModifierImpl);
				ensure(!SkeletalAnimation::Private::GImplMap.Contains(SkeletonModifierImpl->GetClassKeyType()));
				SkeletalAnimation::Private::GImplMap.Add(SkeletonModifierImpl->GetClassKeyType(), SkeletonModifierImpl);
			}
		}
	}
}

void skeletal_animation::UnregisterTypes()
{
	SkeletalAnimation::Private::GImplMap.Empty();
}

const IEntitySkeletonModifierImplInterface* skeletal_animation::GetImplForModifier(TInterfaceInstance<verse::modifier> InModifier)
{
	// We may be keyed off the asset if this is a skeletal_animation
	if (verse::skeletal_animation* SkeletalAnimation = Cast<verse::skeletal_animation>(InModifier.GetObject().Get()))
	{
		return SkeletalAnimation::Private::GImplMap.FindRef(SkeletalAnimation->GetAsset()->GetClass()->GetClassPathName());
	}
	// We may be keyed off the modifier itself if it is not a skeletal_animation
	else if (const IEntitySkeletonModifierImplInterface* Modifier = SkeletalAnimation::Private::GImplMap.FindRef(InModifier.GetObject().Get()->GetClass()->GetClassPathName()))
	{
		return Modifier;
	}

	return nullptr;
}

TValueOrError<UObject*, skeletal_animation::EAssetError> skeletal_animation::GetUEAsset() const
{
	TNonNullPtr<asset> VerseAsset = GetAsset();
	if (UObject* Asset = VerseAsset->GetSoftObjectPtr().Get())
	{
		return MakeValue(Asset);
	}
	return MakeError(EAssetError::UnloadedAsset);
}

TNonNullPtr<asset> skeletal_animation::GetAsset() const
{
	return static_cast<asset*>(InternalAsset->GetObject().Get());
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

void skeletal_animation::CustomEvaluate(const FEntityModifierContext& InContext)
{
	LazyCreate();

	// Participate in relevancy traversals
	if (FEntityModifierEvaluateRelevancyContextData* RelevancyContextData = InContext.ContextData.GetPtr<FEntityModifierEvaluateRelevancyContextData>())
	{
		RecordRelevancy(RelevancyContextData->Source);
	}

	// Collect this animation's UAF layer element into the context token, in visitation order
	if (FEntitySkeletonModifierUAFContextData* UAFContextData = InContext.ContextData.GetPtr<FEntitySkeletonModifierUAFContextData>())
	{
		if (const IEntitySkeletonModifierImplInterface* ImplInterface = WeakImpl.Get())
		{
			ImplInterface->EnsureUAFDataPresent(this, UAFContextData->System);
		}
		if (UAFLayerStackElement.IsValid())
		{
			UAFContextData->CollectedElements.Add(*UAFLayerStackElement.Get());
		}
	}
}

bool skeletal_animation::TryCreateModifier()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::OnCreateModifier.", *verse::Modifiers::NetModeToString(this));

	UWorld* World = GetWorld();
	if (!ensure(World != nullptr))
	{
		return false;
	}
	
	const bool bIsServer = GetWorld()->IsNetMode(NM_DedicatedServer);

	// Request a load, will not do anything if already loaded
	RequestAssetLoad();
	
	// Need to have replicated initial state
	if (bIsServer)
	{
		CurrentSeconds.Time = 0.0;
		CurrentSeconds.Generation++;
	}
	else if (!bReplicatedCurrentSeconds)
	{
		return false;
	}

	// Forward to implementation
	if (const IEntitySkeletonModifierImplInterface* ImplInterface = WeakImpl.Get())
	{
		ImplInterface->OnSkeletonModifierCreate(this);
	}

	// Register any events
	if (!bRegisteredPreFinishEvent)
	{
		FMassEntityView MassEntityView = verse::Easing::MassUtils::GetEntityView(this, GetMassEntityHandle());
		if (MassEntityView.IsValid())
		{
			if (FEntityTimerFragment* TimerFragment = MassEntityView.GetFragmentDataPtr<FEntityTimerFragment>())
			{
				if (PreFinishEventTimeInternal.Get().IsSet())
				{
					TimerFragment->AddOrUpdateEvent(GET_FUNCTION_NAME_STRING_CHECKED(skeletal_animation, PreFinishEvent), PreFinishEventTimeInternal.Get().GetValue());
					bRegisteredPreFinishEvent = true;
				}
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
	
	return true;
}

void skeletal_animation::OnDestroyModifier()
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::OnDestroyModifier.", *verse::Modifiers::NetModeToString(this));

	if (const IEntitySkeletonModifierImplInterface* ImplInterface = WeakImpl.Get())
	{
		ImplInterface->OnSkeletonModifierDestroy(this);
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

void skeletal_animation::RequestAssetLoad()
{
	TNonNullPtr<verse::asset> VerseAsset = GetAsset();
	if (VerseAsset->GetSoftObjectPtr().IsLoaded())
	{
		// Already loaded, nothing to do
		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Asset already loaded.", *Modifiers::NetModeToString(this));
		return;
	}
	
	if (AssetLoadHandle.IsValid())
	{
		// Request already in progress, nothing to do
		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Async load in progress", *Modifiers::NetModeToString(this));
		return;
	}

	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Requesting async load", *Modifiers::NetModeToString(this));

	// Request asset to be loaded before we add to the stack
	AssetLoadHandle = VerseAsset->AsyncLoad(FStreamableDelegate::CreateWeakLambda(this, [this]()
	{
		TValueOrError<UObject*, skeletal_animation::EAssetError> AssetOrError = GetUEAsset();
		ensure(AssetOrError.HasValue());

		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::RequestAssetLoad: Async load complete", *Modifiers::NetModeToString(this));

		AssetLoadHandle.Reset();
	}));
	
	ensure(AssetLoadHandle.IsValid());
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
	WeakImpl = Cast<IEntitySkeletonModifierImplInterface>(SkeletalAnimation::Private::GImplMap.FindRef(GetAsset()->GetClass()->GetClassPathName()));

	HandleNativeConstructInternal();
}

void skeletal_animation::SetProperty(verse::string const& InPropertyName, FVerseValue const& NewValue)
{
	if (const IEntitySkeletonModifierImplInterface* ImplInterface = Cast<IEntitySkeletonModifierImplInterface>(SkeletalAnimation::Private::GImplMap.FindRef(GetAsset()->GetClass()->GetClassPathName())))
	{
		ImplInterface->HandleSetPropertyFromVerse(this, InPropertyName, NewValue);
	}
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
		if (const IEntitySkeletonModifierImplInterface* ImplInterface = WeakImpl.Get())
		{
			UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::ProcessPlayPauseStop:Play: %ls", *Modifiers::NetModeToString(this), *GetName());
			ImplInterface->HandlePlay(this);
		}
	}
	else
	{
		if (const IEntitySkeletonModifierImplInterface* ImplInterface = WeakImpl.Get())
		{
			UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::ProcessPlayPauseStop:Pause: %ls", *Modifiers::NetModeToString(this), *GetName());
			ImplInterface->HandlePause(this);
		}
	}

	if (ProcessedCurrentSecondsGeneration != CurrentSeconds.Generation)
	{
		if (const IEntitySkeletonModifierImplInterface* ImplInterface = WeakImpl.Get())
		{
			UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: skeletal_animation::ProcessPlayPauseStop:Stop: %ls", *Modifiers::NetModeToString(this), *GetName());
			ImplInterface->HandleSetCurrentTime(this, CurrentSeconds.Time);
		}

		ProcessedCurrentSecondsGeneration = CurrentSeconds.Generation;
	}
}

}
