// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityEasingModifier.h"

#include "SceneGraph.easing_modifier_base.gen.ipp"
#include "SceneGraph.easing_modifier.gen.ipp"
#include "SceneGraph.easing_window.gen.ipp"
#include "Verse.modifier.gen.h"
#include "EntityModifiersUtils.h"
#include "ExecutionEngine.h"
#include "IEntityEasingModifierImplInterface.h"
#include "IEntityModifierEvaluateRelevancySource.h"
#include "IEntityTimerInterface.h"
#include "MassExecutionContext.h"
#include "SimulationEntity.h"
#include "VerseModifierStack.h"
#include "Mass/EntityEasingModifierFragment.h"
#include "Mass/EntityEasingModifierSampledEasingFragment.h"
#include "Mass/MassUtils.h"
#include "Net/Core/PushModel/PushModel.h"
#include "UObject/UObjectIterator.h"
#include "Verse.Verse.gen.h"
#include "VerseEvent.h"
#include "Mass/EntityTimerFragment.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Vector3.h"
#include "VerseValue.h"
#include "Mass/EntityModifierEvaluateRelevancyFragment.h"

namespace verse::Easing
{
	FVerseValue Lerp(FVerseValue const& InFrom, FVerseValue const& InTo, double InParameter)
	{
		if (InFrom.Is<double>())
		{
			const double From = InFrom.AsChecked<double>();
			const double To = InTo.AsChecked<double>();
			return FVerseValue(FMath::Lerp(From, To, InParameter));
		}
		else if (InFrom.Is<FVVector3>())
		{
			const FVVector3 From = InFrom.AsChecked<FVVector3>();
			const FVVector3 To = InTo.AsChecked<FVVector3>();
			return FVerseValue(FVVector3{ 
				.Forward = FMath::Lerp(From.Forward, To.Forward, InParameter),
				.Left = FMath::Lerp(From.Left, To.Left, InParameter),
				.Up = FMath::Lerp(From.Up, To.Up, InParameter) });
		}
		else if (InFrom.Is<FVRotation>())
		{
			const FVRotation From = InFrom.AsChecked<FVRotation>();
			const FVRotation To = InTo.AsChecked<FVRotation>();
			return FVerseValue(FVRotation{ .Quaternion = FQuat::Slerp(From.Quaternion, To.Quaternion, InParameter) });
		}
		else if (InFrom.Is<FVTransform>())
		{
			const FVTransform From = InFrom.AsChecked<FVTransform>();
			const FVTransform To = InTo.AsChecked<FVTransform>();
			return FVerseValue(FVTransform{
				.Translation = FVVector3{
					.Forward = FMath::Lerp(From.Translation.Forward, To.Translation.Forward, InParameter),
					.Left = FMath::Lerp(From.Translation.Left, To.Translation.Left, InParameter),
					.Up = FMath::Lerp(From.Translation.Up, To.Translation.Up, InParameter) },
				.Rotation = FVRotation{ .Quaternion = FQuat::Slerp(From.Rotation.Quaternion, To.Rotation.Quaternion, InParameter) },
				.Scale = FVVector3{
					.Forward = FMath::Lerp(From.Scale.Forward, To.Scale.Forward, InParameter),
					.Left = FMath::Lerp(From.Scale.Left, To.Scale.Left, InParameter),
					.Up = FMath::Lerp(From.Scale.Up, To.Scale.Up, InParameter) } });
		}

		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("Unimplemented linear type: %s."), *WriteToString<256>(InFrom.GetDiagnosticString()));
		return InFrom;
	}
} // namespace verse::Easing

void UEntityEasingModifierBase::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
}

void UEntityEasingModifierBase::OnRep_EaseRequest()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnRep_EaseRequest.", *verse::Modifiers::NetModeToString(this));

	LazyCreate();
	ProcessEaseRequest();
}

void UEntityEasingModifierBase::OnRep_ClientData()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnRep_ClientData.", *verse::Modifiers::NetModeToString(this));

	bInitialClientDataReplicated = true;
	LazyCreate();
}

void UEntityEasingModifierBase::ProcessEaseRequest()
{
	// Check here for whether a request was made, as the onrep will be called for late-joiners and a request may not have been made
	if (EaseRequest.RequestCount == ProcessedRequestCount)
	{
		return;
	}

	// Absorb the request so we dont process it again
	ProcessedRequestCount = EaseRequest.RequestCount;

	if (EaseRequest.Type == FEntityEasingModifierEaseRequestType::None)
	{
		return;
	}
	
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::ProcessEaseRequest: %ls.", *verse::Modifiers::NetModeToString(this), EaseRequest.Type == FEntityEasingModifierEaseRequestType::EaseIn ? TEXT("EaseIn") : TEXT("EaseOut"));
	
	verse::easing_modifier* EasingModifier = CastChecked<verse::easing_modifier>(this);
	EasingModifier->AddMassEasingFragment();

	UWorld* World = GetWorld();
	if (World)
	{
		FMassEntityView EntityView = verse::Easing::MassUtils::GetEntityView(this, GetMassEntityHandle());
		if (EntityView.IsValid())
		{
			FEntityEasingModifierFragment* ModifierFragment = EntityView.GetFragmentDataPtr<FEntityEasingModifierFragment>();
			FEntityTimerFragment* TimerFragment = EntityView.GetFragmentDataPtr<FEntityTimerFragment>();

			if (ModifierFragment && TimerFragment)
			{
				if (EaseRequest.Type == FEntityEasingModifierEaseRequestType::EaseIn)
				{
					bIsEaseInActive = true;
					EaseInStartTime = TimerFragment->CurrentTime;
					if (EaseRequest.bReplace)
					{
						ClientData.SampledEaseIn = EaseRequest.SampledEasing;
						ClientData.SampledEaseInDuration = EaseRequest.Duration;
						ClientData.SampledEaseInOffset = EaseRequest.Offset;
					}
					*ModifierFragment = FEntityEasingModifierFragment(CastChecked<verse::easing_modifier>(this));
					ModifierFragment->PreviousTime = TimerFragment->CurrentTime;
				}
				else if (EaseRequest.Type == FEntityEasingModifierEaseRequestType::EaseOut)
				{
					bIsEaseOutActive = true;
					EaseOutStartTime = TimerFragment->CurrentTime;
					if (EaseRequest.bReplace)
					{
						ClientData.SampledEaseOut = EaseRequest.SampledEasing;
						ClientData.SampledEaseOutDuration = EaseRequest.Duration;
						ClientData.SampledEaseOutOffset = EaseRequest.Offset;
					}
					*ModifierFragment = FEntityEasingModifierFragment(CastChecked<verse::easing_modifier>(this));
					ModifierFragment->PreviousTime = TimerFragment->CurrentTime;
				}
				
				if (TimerFragment->State != FEntityTimerFragment::EState::Playing)
				{
					TimerFragment->Play();
				}
			}
		}
	}
}

namespace verse
{

EASING_MODIFIER_IMPL()

namespace Easing
{
	// Global map of value-type class path (the t in easing_modifier(t)) -> modifier implementations. Used by the CustomEvaluate pass.
	static TMap<FTopLevelAssetPath, const IEntityEasingModifierImplInterface*> GValueTypeImplMap;
}

void easing_modifier::RegisterTypes()
{
	Easing::GValueTypeImplMap.Reset();
	for (TObjectIterator<UClass> It; It; ++It)
	{
		const UClass* Class = *It;
		if (Class->ImplementsInterface(UEntityEasingModifierImplInterface::StaticClass()))
		{
			IEntityEasingModifierImplInterface* ImplInterface = Cast<IEntityEasingModifierImplInterface>(Class->GetDefaultObject());
			check(ImplInterface);
			ensure(!Easing::GValueTypeImplMap.Contains(ImplInterface->GetValueType()));
			Easing::GValueTypeImplMap.Add(ImplInterface->GetValueType(), ImplInterface);
		}
	}
}

void easing_modifier::UnregisterTypes()
{
	Easing::GValueTypeImplMap.Empty();
}

bool easing_modifier::TryCreateModifier()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::TryCreateModifier.", *verse::Modifiers::NetModeToString(this));

	UWorld* World = GetWorld();
	if (!ensure(World != nullptr))
	{
		return false;
	}

	if(World->IsNetMode(NM_DedicatedServer))
	{
		// Create sampled approximations of easing modifiers on servers/standalone - modifiers are not necessarily replicated as they
		// may be user defined Verse code.
		// This can potentially cause issues with exotic use cases, such as modifiers that map to large ranges, or very long easing windows, but 
		// covers a multitude of common use cases
		// This unfortunately does not give the user the full <reads> effects with regards to the rest of the Verse heap at the time of use, so 
		// effects may differ.
		// TODO: This may be able to be improved with the use of <predicts> in future.
		ClientData.SampledEaseIn = FEntitySampledEasingModifierNative::MakeFromFunction(EaseInWindow.Get().Easing);
		ClientData.SampledEaseOut = FEntitySampledEasingModifierNative::MakeFromFunction(EaseOutWindow.Get().Easing);

		// Duplicate the easing_window Duration/Offsets alongside their functions, to avoid replicating the easing_windows themselves.
		// TODO: This can be removed alongside the sampling above when easing_window becomes replicatable.
		ClientData.SampledEaseInDuration = EaseInWindow.Get().Duration;
		ClientData.SampledEaseInOffset = EaseInWindow.Get().Offset;
		ClientData.SampledEaseOutDuration = EaseOutWindow.Get().Duration;
		ClientData.SampledEaseOutOffset = EaseOutWindow.Get().Offset;
		bInitialClientDataReplicated = true;
	}

	// Need the client data to be present to continue with the creation process
	if (!bInitialClientDataReplicated)
	{
		UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::TryCreateModifier: Client data not replicated", *verse::Modifiers::NetModeToString(this));
		return false;
	}

	// Until we get a target, we cant process an ease-in request
	if (!Target.Get().GetObject().IsInitialized())
	{
		UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::TryCreateModifier: Target not replicated", *verse::Modifiers::NetModeToString(this));
		return false;
	}

	// Forward creation request to target (we are not created until our target is)
	if(UEntityModifierBase* EntityModifierBase = Cast<UEntityModifierBase>(Target.Get().GetObject().Get()))
	{
		if (!EntityModifierBase->LazyCreate())
		{
			return false;
		}
	}

	// Create mass entity now we have a world
	CreateMassEntity();

	// This will process any ease requests we might have on creation
	ProcessEaseRequest();

	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::TryCreateModifier: Success!", *verse::Modifiers::NetModeToString(this));
	
	return true;
}

void easing_modifier::CreateMassEntity()
{
	if (!GetMassEntityHandle().IsValid())
	{
		UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::CreateMassEntity", *verse::Modifiers::NetModeToString(this));
		
		// Create the Mass entity for the easing_modifier, without the (t:type). Resources live on the modifier itself (not a single owning stack), 
		// so it works standalone and in multiple stacks simultaneously.
		TArray<FConstStructView, TInlineAllocator<3>> Fragments;
		FEntityEasingModifierFragment EasingFragment(this);
		Fragments.Add(FConstStructView::Make(EasingFragment));
		FEntityTimerFragment TimerFragment(this, std::numeric_limits<double>::infinity(), NAME_None);
		Fragments.Add(FConstStructView::Make(TimerFragment));
		FEntityModifierEvaluateRelevancyFragment RelevancyFragment(this);
		Fragments.Add(FConstStructView::Make(RelevancyFragment));

		SetMassEntityHandle(verse::Easing::MassUtils::CreateEntity(this, Fragments));
		ensure(GetMassEntityHandle().IsValid());
	}
}

void easing_modifier::AddMassEasingFragment()
{
	FMassEntityView EntityView = Easing::MassUtils::GetEntityView(this, GetMassEntityHandle());
	if (EntityView.IsValid())
	{
		// Add easing fragment if we dont have one already
		if (!EntityView.HasFragment<FEntityEasingModifierSampledEasingFragment>())
		{
			TArray<FConstStructView, TInlineAllocator<1>> Fragments;
			FEntityEasingModifierSampledEasingFragment SampledEasingFragment(this);
			Fragments.Add(FConstStructView::Make(SampledEasingFragment));
			Easing::MassUtils::AddFragmentListToEntity(this, GetMassEntityHandle(), Fragments);
		}
	}
}

void easing_modifier::OnDestroyModifier()
{
	DestroyMassEntity();
}

void easing_modifier::DestroyMassEntity()
{
	if (GetMassEntityHandle().IsValid())
	{
		UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::DestroyMassEntity", *verse::Modifiers::NetModeToString(this));

		// Destroying the Mass entity also removes the easing UAF fragment (FEntitySkeletonEasingModifierUAFFragment)
		// that EnsureUAFDataPresent added to it, so the graph is released here rather than on stack removal.
		verse::Easing::MassUtils::DestroyEntity(this, GetMassEntityHandle());
		SetMassEntityHandle(FMassEntityHandle());
	}
}

void easing_modifier::OnTimerEvent(FName InEventName) 
{
	UWorld* World = GetWorld();
	if (World)
	{
		// Signal events on servers to Verse
		if (World->IsNetMode(NM_DedicatedServer))
		{
			auto CallEvent = [](TInterfaceInstance<verse::listenable> InListenable)
			{
				if (event* Event = Cast<event>(InListenable.GetObject().Get()))
				{
					Event->Signal(FVerseValue(verse::tuple<>{}));
				}
			};

			if (InEventName == FEntityEasingModifierFragment::EaseInEvent)
			{
				UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnTimerEvent EaseInEvent", *verse::Modifiers::NetModeToString(this));
				CallEvent(EaseInEvent);
			}
			else if (InEventName == FEntityEasingModifierFragment::PostEaseInEvent)
			{
				UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnTimerEvent PostEaseInEvent", *verse::Modifiers::NetModeToString(this));
				CallEvent(PostEaseInEvent);
			}
			else if (InEventName == FEntityEasingModifierFragment::EaseOutEvent)
			{
				UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnTimerEvent EaseOutEvent", *verse::Modifiers::NetModeToString(this));
				CallEvent(EaseOutEvent);
			}
			else if (InEventName == FEntityEasingModifierFragment::PostEaseOutEvent)
			{
				UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnTimerEvent PostEaseOutEvent", *verse::Modifiers::NetModeToString(this));
				CallEvent(PostEaseOutEvent);

				// Once we have eased-out, we destroy our mass entity so we dont perform any more work
				// until another ease-in
				DestroyMassEntity();
			}
			else
			{
				ensureAlwaysMsgf(false, TEXT("easing_modifier::OnTimerEvent: Unhandled event %s"), *InEventName.ToString());
			}
		}
		// On clients, process only events that have internal effects
		else
		{
			if (InEventName == FEntityEasingModifierFragment::PostEaseOutEvent)
			{
				UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnTimerEvent PostEaseOutEvent", *verse::Modifiers::NetModeToString(this));

				// Once we have eased-out, we destroy our mass entity so we dont perform any more work
				// until another ease-in
				DestroyMassEntity();
			}
		}
	}
}


FVerseValue easing_modifier::Evaluate(FVerseValue const& InValue)
{
	UWorld* World = GetWorld();
	if (ensure(World))
	{
		const TIfNoRuntimeError<FVerseValue> TargetValue = verse::modifier(Target.Get())->Evaluate(FExecutionContext::GetActiveContext(), InValue);
		if (TargetValue.GetNativeCallResult() == EVerseNativeCallResult::Valid)
		{
			FMassEntityView EntityView = Easing::MassUtils::GetEntityView(this, GetMassEntityHandle());
			if (EntityView.IsValid())
			{
				if (const FEntityEasingModifierSampledEasingFragment* EasingFragment = EntityView.GetFragmentDataPtr<FEntityEasingModifierSampledEasingFragment>())
				{
					return Easing::Lerp(InValue, TargetValue.GetValue(), EasingFragment->Result);
				}
			}
		}
	}

	return InValue;
}

const IEntityEasingModifierImplInterface* easing_modifier::GetEasingImpl(TObjectPtr<UStruct> InStructType) const
{
	if (CachedImpl == nullptr)
	{
		// The InStructType encodes the type t
		CachedImpl = Cast<UObject>(Easing::GValueTypeImplMap.FindRef(InStructType->GetStructPathName()));
	}
	return Cast<IEntityEasingModifierImplInterface>(CachedImpl);
}

void easing_modifier::CustomEvaluate(const FEntityModifierContext& InContext)
{
	LazyCreate();

	// Forward to impl if we have one
	if (const IEntityEasingModifierImplInterface* ImplInterface = GetEasingImpl(InContext.Type))
	{
		ImplInterface->CustomEvaluate(this, InContext);
	}
}

void easing_modifier::EaseIn()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::EaseIn: Requesting ease-in.", *verse::Modifiers::NetModeToString(this));

	LazyCreate();

	// May need to recreate Mass entity if we cleared it up earlier
	CreateMassEntity();

	EaseRequest.RequestCount++;
	EaseRequest.Type = FEntityEasingModifierEaseRequestType::EaseIn;

	ProcessEaseRequest();
}

void easing_modifier::EaseIn(verse::easing_window const& InEaseInWindow)
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::EaseIn: Requesting ease-in.", *verse::Modifiers::NetModeToString(this));

	LazyCreate();

	// May need to recreate Mass entity if we cleared it up earlier
	CreateMassEntity();

	EaseRequest.RequestCount++;
	EaseRequest.Type = FEntityEasingModifierEaseRequestType::EaseIn;

	// Override the ease-in window as the user supplied one
	ClientData.SampledEaseIn = FEntitySampledEasingModifierNative::MakeFromFunction(InEaseInWindow.Easing);
	ClientData.SampledEaseInDuration = InEaseInWindow.Duration;
	ClientData.SampledEaseInOffset = InEaseInWindow.Offset;
	EaseRequest.SampledEasing = ClientData.SampledEaseIn;
	EaseRequest.Duration = ClientData.SampledEaseInDuration;
	EaseRequest.Offset = ClientData.SampledEaseInOffset;
	EaseRequest.bReplace = true;

	ProcessEaseRequest();
}

void easing_modifier::EaseOut()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::EaseOut: Requesting ease-out.", *verse::Modifiers::NetModeToString(this));

	LazyCreate();

	EaseRequest.RequestCount++;
	EaseRequest.Type = FEntityEasingModifierEaseRequestType::EaseOut;

	ProcessEaseRequest();
}

void easing_modifier::EaseOut(verse::easing_window const& InEaseOutWindow)
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::EaseOut: Requesting ease-out.", *verse::Modifiers::NetModeToString(this));

	LazyCreate();

	EaseRequest.RequestCount++;
	EaseRequest.Type = FEntityEasingModifierEaseRequestType::EaseOut;

	// Override the ease-out window as the user supplied one
	ClientData.SampledEaseOut = FEntitySampledEasingModifierNative::MakeFromFunction(InEaseOutWindow.Easing);
	ClientData.SampledEaseOutDuration = InEaseOutWindow.Duration;
	ClientData.SampledEaseOutOffset = InEaseOutWindow.Offset;
	EaseRequest.SampledEasing = ClientData.SampledEaseOut;
	EaseRequest.Duration = ClientData.SampledEaseOutDuration;
	EaseRequest.Offset = ClientData.SampledEaseOutOffset;
	EaseRequest.bReplace = true;

	ProcessEaseRequest();
}

void easing_modifier::OnRep_Target()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnRep_Target: Target replicated.", *verse::Modifiers::NetModeToString(this));

	LazyCreate();
}

void easing_modifier::NativeConstructInternal()
{
	HandleNativeConstructInternal();
}

}
