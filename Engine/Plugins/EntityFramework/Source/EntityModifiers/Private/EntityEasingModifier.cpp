// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityEasingModifier.h"

#include "EntityModifiersModule.h"
#include "SceneGraph.easing_modifier_base.gen.ipp"
#include "SceneGraph.easing_modifier.gen.ipp"
#include "SceneGraph.easing_window.gen.ipp"
#include "Verse.modifier.gen.h"
#include "EntityModifiersUtils.h"
#include "ExecutionEngine.h"
#include "IEntityModifierImplInterface.h"
#include "IEntityModifierRelevancyTarget.h"
#include "IEntityTimerInterface.h"
#include "Mass/ExecutionContext.h"
#include "SimulationEntity.h"
#include "VerseModifierStack.h"
#include "Mass/EntityEasingModifierFragment.h"
#include "Mass/EntityEasingModifierSampledEasingFragment.h"
#include "Mass/MassUtils.h"
#include "Net/Core/PushModel/PushModel.h"
#include "UObject/UObjectIterator.h"
#include "Verse.h"
#include "VerseEvent.h"
#include "Mass/EntityTimerFragment.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Vector3.h"
#include "VerseValue.h"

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
	EasingModifier->AddMassEasingFragments();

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

bool easing_modifier::TryCreateModifier()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::TryCreateModifier.", *verse::Modifiers::NetModeToString(this));

	UWorld* World = GetWorld();
	if (!ensure(World != nullptr))
	{
		return false;
	}

	// Create mass entity now we have a world
	CreateMassEntity();
	
	// Mass entity can fail to create here - e.g. if we are creating during world startup where the mass world subsystem is not yet created 
	if (!GetMassEntityHandle().IsValid())
	{
		return false;
	}

	if(World->IsNetMode(NM_DedicatedServer) && !bInitialClientDataReplicated)
	{
		// Create sampled approximations of easing modifiers on servers - modifiers are not necessarily replicated as they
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

	if (const IEntityModifierImplInterface* ImplInterface = GetCachedModifierImpl())
	{
		ImplInterface->OnModifierCreate(this);
	}

	// This will process any ease requests we might have on creation
	ProcessEaseRequest();

	// Our resources have changed, so any stack we are a member of needs reconciling
	InvalidateRelevancyTargets();

	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::TryCreateModifier: Success!", *verse::Modifiers::NetModeToString(this));
	
	return true;
}

void easing_modifier::CreateMassEntity()
{
	if (!GetMassEntityHandle().IsValid())
	{
		UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::CreateMassEntity", *verse::Modifiers::NetModeToString(this));

		// Deliberately created with no fragments. The easing and timer fragments are added by AddMassEasingFragments
		// when an ease starts and removed again by RemoveMassEasingFragments when it finishes, so that the easing and
		// timer processors only match this entity while it is actually easing. This entity therefore sits in an empty
		// archetype whenever it is idle, which Mass supports: an archetype always reserves space for the entity handle
		// itself, so the chunk layout stays valid with zero fragments.
		SetMassEntityHandle(verse::Easing::MassUtils::CreateEntity(this, {}));
	}
}

void easing_modifier::AddMassEasingFragments()
{
	FMassEntityView EntityView = Easing::MassUtils::GetEntityView(this, GetMassEntityHandle());
	if (EntityView.IsValid())
	{
		// Add easing fragment if we dont have one already
		if (!EntityView.HasFragment<FEntityEasingModifierSampledEasingFragment>())
		{
			TArray<FConstStructView, TInlineAllocator<3>> Fragments;
			FEntityEasingModifierSampledEasingFragment SampledEasingFragment(this);
			Fragments.Add(FConstStructView::Make(SampledEasingFragment));
			FEntityEasingModifierFragment EasingFragment(this);
			Fragments.Add(FConstStructView::Make(EasingFragment));
			FEntityTimerFragment TimerFragment(this, std::numeric_limits<double>::infinity(), NAME_None);
			Fragments.Add(FConstStructView::Make(TimerFragment));
			Easing::MassUtils::AddFragmentListToEntity(this, GetMassEntityHandle(), Fragments);
		}
	}
}

void easing_modifier::RemoveMassEasingFragments()
{
	FMassEntityView EntityView = Easing::MassUtils::GetEntityView(this, GetMassEntityHandle());
	if (EntityView.IsValid())
	{
		Easing::MassUtils::RemoveFragmentListFromEntity(this, GetMassEntityHandle(), 
			{ 
				FEntityEasingModifierSampledEasingFragment::StaticStruct(),
				FEntityEasingModifierFragment::StaticStruct(),
				FEntityTimerFragment::StaticStruct()
			});
	}
}

void easing_modifier::OnDestroyModifier()
{
	if (GetMassEntityHandle().IsValid())
	{
		UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnDestroyModifier", *verse::Modifiers::NetModeToString(this));

		if (const IEntityModifierImplInterface* ImplInterface = GetCachedModifierImpl())
		{
			ImplInterface->OnModifierDestroy(this);
		}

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

				// Once we have eased-out, we remove the easing fragments so we dont perform any more work until another ease-in
				RemoveMassEasingFragments();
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

				// Once we have eased-out, we remove the easing fragments so we dont perform any more work until another ease-in
				RemoveMassEasingFragments();
			}
		}
	}
}

TConstArrayView<TInterfaceInstance<verse::modifier>> easing_modifier::GetLinkedModifiers() const
{
	if (Target.Get().GetObject().IsInitialized())
	{
		return TConstArrayView<TInterfaceInstance<verse::modifier>>(&Target.Get(), 1);
	}
	return TConstArrayView<TInterfaceInstance<verse::modifier>>();
}

void easing_modifier::OnRelevantWith(TNotNull<IEntityModifierRelevancyTarget*> InTarget)
{
	if(const IEntityModifierImplInterface* ModifierImpl = GetModifierImpl(InTarget->GetStructType()))
	{
		ModifierImpl->OnRelevantWith(this, InTarget);
	}
}

void easing_modifier::OnRemoveRelevantWith(TNotNull<IEntityModifierRelevancyTarget*> InTarget)
{
	if(const IEntityModifierImplInterface* ModifierImpl = GetModifierImpl(InTarget->GetStructType()))
	{
		ModifierImpl->OnRemoveRelevantWith(this, InTarget);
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
