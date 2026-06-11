// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityEasingModifier.h"

#include "SceneGraph.easing_modifier_base.gen.ipp"
#include "SceneGraph.easing_modifier.gen.ipp"
#include "SceneGraph.easing_window.gen.ipp"
#include "Verse.modifier.gen.h"
#include "EntityModifiersUtils.h"
#include "ExecutionEngine.h"
#include "IEntityEasingModifierImplInterface.h"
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

void UEntityEasingModifierBase::OnRep_EaseOutRequest()
{
	// Check here for whether a request was made, as the onrep will be called for late-joiners and a request may not have been made
	if (!EaseOutRequest.bRequested)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (World)
	{
		FMassEntityView EntityView = verse::Easing::MassUtils::GetEntityView(this, GetMassEntityHandle());
		if (EntityView.IsValid())
		{
			FEntityEasingModifierFragment* ModifierFragment = EntityView.GetFragmentDataPtr<FEntityEasingModifierFragment>();
			FEntityTimerFragment* TimerFragment = EntityView.GetFragmentDataPtr<FEntityTimerFragment>();

			if (ModifierFragment && TimerFragment && !TimerFragment->bExpired)
			{
				if (EaseOutRequest.bReplaceEaseOut)
				{
					SampledEaseOut = EaseOutRequest.SampledEaseOut;
					ModifierFragment->EaseOutOffset = EaseOutRequest.Offset;
					ModifierFragment->EaseOutDuration = EaseOutRequest.Duration;
				}

				// Note we dont do server-time latency compensation here as we want the apparent blend to be smooth on clients
				const double Time = verse::Verse::GetSecondsSinceEpoch();

				// Set timeline end time to current time + ease-out duration so we begin easing out
				TimerFragment->SetEndTime(FMath::Min(Time + ModifierFragment->EaseOutOffset + ModifierFragment->EaseOutDuration, TimerFragment->EndTime));
			}
		}
	}
}

namespace verse
{

EASING_MODIFIER_IMPL()

namespace Easing
{
	// Global map of stack impl class path -> modifier implementations
	static TMap<FTopLevelAssetPath, const IEntityEasingModifierImplInterface*> GImplMap;
}

void easing_modifier::RegisterTypes()
{
	Easing::GImplMap.Reset();
	for (TObjectIterator<UClass> It; It; ++It)
	{
		const UClass* Class = *It;
		if (Class->ImplementsInterface(UEntityEasingModifierImplInterface::StaticClass()))
		{
			IEntityEasingModifierImplInterface* ImplInterface = Cast<IEntityEasingModifierImplInterface>(Class->GetDefaultObject());
			check(ImplInterface);
			ensure(!Easing::GImplMap.Contains(ImplInterface->GetStackType()));
			Easing::GImplMap.Add(ImplInterface->GetStackType(), ImplInterface);
		}
	}
}

void easing_modifier::UnregisterTypes()
{
	Easing::GImplMap.Empty();
}

void easing_modifier::OnBindToStack()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnBindToStack.", *verse::Modifiers::NetModeToString(this));
	
	// Bind to a world if we havent already. This is here to catch modifiers in stacks that held on entities in editor worlds
	BindToEntity();

	if (Target.Get().GetObject().IsInitialized())
	{
		if (IVerseModifierImplInterface* TargetImpl = Cast<IVerseModifierImplInterface>(Target.Get().GetObject().Get()))
		{
			TargetImpl->BindToStack(GetStack(), GetCancelable());
		}
	}
}

void easing_modifier::OnModifierAdded()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnModifierAdded.", *verse::Modifiers::NetModeToString(this));

	check(GetStack());

	// Should have a world by now
	UWorld* World = GetWorld();
	if (!ensure(World != nullptr))
	{
		return;
	}

	// Create the Mass entity for the easing_modifier, without the (t:type).
	// We do this because at the point that we need to create this, we are either:
	// - Creating this from an archetype/constructor on the server from Verse
	// - Replicating this to a client as a root object
	// and cannot determine the (t:type) of this modifier. This is due to Verse being unable to supply this information in the general case (e.g. this
	// modifier might be being constructed as part of a parametric function)
	TArray<FConstStructView, TInlineAllocator<3>> Fragments;
	FEntityEasingModifierFragment EasingFragment(this);
	Fragments.Add(FConstStructView::Make(EasingFragment));
	FEntityTimerFragment TimerFragment(CastChecked<IEntityTimerInterface>(this));
	Fragments.Add(FConstStructView::Make(TimerFragment));
	FEntityEasingModifierSampledEasingFragment SampledEasingFragment(this);
	Fragments.Add(FConstStructView::Make(SampledEasingFragment));

	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnModifierAdded: Creating Mass entity.", *verse::Modifiers::NetModeToString(this));
	SetMassEntityHandle(verse::Easing::MassUtils::CreateEntity(this, Fragments));

	// Forward to target
	if (IVerseModifierImplInterface* TargetImpl = Cast<IVerseModifierImplInterface>(Target->GetObject().Get()))
	{
		TargetImpl->BindToStack(GetStack(), GetCancelable());
		TargetImpl->OnModifierAdded();
	}

	verse::modifier_stack* Stack = GetStack();
	if (TSubclassOf<UVerseModifierStackImpl> StackImpl = Stack->GetImplClass())
	{
		// See if we have an impl for our (t:type) (derived from stack type for now)
		if (const IEntityEasingModifierImplInterface* ImplInterface = Cast<IEntityEasingModifierImplInterface>(Easing::GImplMap.FindRef(StackImpl->GetClassPathName())))
		{
			// Entity should be created by now
			ensure(GetMassEntityHandle().IsValid());

			ImplInterface->OnEasingModifierAdded(Stack, GetCancelable(), this);
		}
	}
}

void easing_modifier::OnModifierRemoved()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnModifierRemoved.", *verse::Modifiers::NetModeToString(this));
	
	verse::modifier_stack* Stack = GetStack();
	check(Stack);

	// Forward to target
	if (IVerseModifierImplInterface* TargetImpl = Cast<IVerseModifierImplInterface>( Target->GetObject().Get()))
	{
		TargetImpl->OnModifierRemoved();
	}

	if (TSubclassOf<UVerseModifierStackImpl> StackImpl = Stack->GetImplClass())
	{
		if (const IEntityEasingModifierImplInterface* ImplInterface = Cast<IEntityEasingModifierImplInterface>(Easing::GImplMap.FindRef(StackImpl->GetClassPathName())))
		{
			// Entity should still be valid
			ensure(GetMassEntityHandle().IsValid());

			ImplInterface->OnEasingModifierRemoved(Stack, this);
		}
	}

	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnModifierRemoved: Destroying Mass entity.", *verse::Modifiers::NetModeToString(this));
	verse::Easing::MassUtils::DestroyEntity(this, GetMassEntityHandle());
	SetMassEntityHandle(FMassEntityHandle());
}

void easing_modifier::OnUnbindFromStack()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnUnbindFromStack.", *verse::Modifiers::NetModeToString(this));

	if (IVerseModifierImplInterface* TargetImpl = Cast<IVerseModifierImplInterface>(Target.Get().GetObject().Get()))
	{
		TargetImpl->UnbindFromStack();
	}
}

bool easing_modifier::RequestResourcesReady()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::RequestResourcesReady.", *verse::Modifiers::NetModeToString(this));

	if (Target.Get().GetObject().IsInitialized() && GetEntity() != nullptr)
	{
		if (IVerseModifierImplInterface* TargetImpl = Cast<IVerseModifierImplInterface>(Target.Get().GetObject().Get()))
		{
			if (TargetImpl->RequestResourcesReady())
			{
				UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::RequestResourcesReady: Resources ready.", *verse::Modifiers::NetModeToString(this));
				return true;
			}

			UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::RequestResourcesReady: Target resources not ready.", *verse::Modifiers::NetModeToString(this));
		}
	}
	if (!Target.Get().GetObject().IsInitialized())
	{
		UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::RequestResourcesReady: Target not replicated.", *verse::Modifiers::NetModeToString(this));
	}
	if (GetEntity() == nullptr)
	{
		UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::RequestResourcesReady: Entity not set/replicated.", *verse::Modifiers::NetModeToString(this));
	}
	return false;
}

TOptional<double> easing_modifier::GetLifetime() const
{
	if (Target.Get().GetObject().IsInitialized())
	{
		if (IEntityTimerInterface* EasingTimeline = Cast<IEntityTimerInterface>(Target.Get().GetObject().Get()))
		{
			return EasingTimeline->GetLifetime();
		}
		else
		{
			return TOptional<double>(std::numeric_limits<double>::infinity());
		}
	}
	else
	{
		return TOptional<double>();
	}
}

void easing_modifier::OnTimerCompleted() 
{
#if WITH_SERVER_CODE
	UWorld* World = GetWorld();
	if (World && (World->IsNetMode(NM_DedicatedServer) || World->IsNetMode(NM_Standalone)))
	{
		if (verse::modifier_stack* Stack = GetStack())
		{
			Stack->CancelOnServer(GetCancelable());
		}
	}
#endif
}

void easing_modifier::OnBindToWorld()
{
	UWorld* World = GetWorld();
	if (!ensure(World != nullptr))
	{
		return;
	}

#if WITH_SERVER_CODE
	if(World->IsNetMode(NM_DedicatedServer) || World->IsNetMode(NM_Standalone))
	{
		// Create sampled approximations of easing modifiers on servers/standalone - modifiers are not necessarily replicated as they
		// may be user defined Verse code.
		// This can potentially cause issues with exotic use cases, such as modifiers that map to large ranges, or very long easing windows, but 
		// covers a multitude of common use cases
		// This unfortunately does not give the user the full <reads> effects with regards to the rest of the Verse heap at the time of use, so 
		// effects may differ.
		// TODO: This may be able to be improved with the use of <predicts> in future.
		SampledEaseIn = FEntitySampledEasingModifierNative::MakeFromFunction(EaseInWindow.Get().Easing);
		if (EaseOutRequest.bRequested && EaseOutRequest.bReplaceEaseOut)
		{
			SampledEaseOut = EaseOutRequest.SampledEaseOut;
		}
		else
		{
			SampledEaseOut = FEntitySampledEasingModifierNative::MakeFromFunction(EaseOutWindow.Get().Easing);
		}

		// Duplicate the easing_window Duration/Offsets alongside their functions, to avoid replicating the easing_windows themselves.
		// TODO: This can be removed alongside the sampling above when easing_window becomes replicatable.
		SampledEaseInDuration = EaseInWindow.Get().Duration;
		SampledEaseInOffset = EaseInWindow.Get().Offset;
		SampledEaseOutDuration = EaseOutWindow.Get().Duration;
		SampledEaseOutOffset = EaseOutWindow.Get().Offset;
	}
#endif
}

void easing_modifier::OnUnbindFromWorld()
{

}

void easing_modifier::OnBeginSimulation()
{
	if (Target.Get().GetObject().IsInitialized())
	{
		if (UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(Target.Get().GetObject().Get()))
		{
			EntityModifier->BeginSimulation();
		}
	}
}

void easing_modifier::OnEndSimulation()
{
	if (Target.Get().GetObject().IsInitialized())
	{
		if (UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(Target.Get().GetObject().Get()))
		{
			EntityModifier->EndSimulation();
		}
	}
}

FVerseValue easing_modifier::Evaluate(FVerseValue const& InValue) const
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
				const FEntityEasingModifierSampledEasingFragment& EasingFragment = EntityView.GetFragmentData<FEntityEasingModifierSampledEasingFragment>();
				return Easing::Lerp(InValue, TargetValue.GetValue(), EasingFragment.Result);
			}
		}
	}

	return InValue;
}

void easing_modifier::EaseOut(TOptional<verse::easing_window> const& InEaseOutWindow)
{
	UWorld* World = GetWorld();
	if (ensure(World))
	{
		FMassEntityView EntityView = Easing::MassUtils::GetEntityView(this, GetMassEntityHandle());
		if (EntityView.IsValid())
		{
			FEntityEasingModifierFragment& ModifierFragment = EntityView.GetFragmentData<FEntityEasingModifierFragment>();
			FEntityTimerFragment& TimerFragment = EntityView.GetFragmentData<FEntityTimerFragment>();
			const double Time = verse::Verse::GetSecondsSinceEpoch();

			EaseOutRequest.bRequested = true;

			// Override the ease-out window if the user supplied one
			if (InEaseOutWindow.IsSet())
			{
				const easing_window& EasingWindow = InEaseOutWindow.GetValue();
				SampledEaseOut = FEntitySampledEasingModifierNative::MakeFromFunction(EasingWindow.Easing);
				ModifierFragment.EaseOutOffset = static_cast<float>(EasingWindow.Offset);
				ModifierFragment.EaseOutDuration = static_cast<float>(EasingWindow.Duration);

				EaseOutRequest.SampledEaseOut = SampledEaseOut;
				EaseOutRequest.Duration = ModifierFragment.EaseOutDuration;
				EaseOutRequest.Offset = ModifierFragment.EaseOutOffset;
				EaseOutRequest.bReplaceEaseOut = true;
			}

			// Set timeline end time to current time + ease-out duration so we begin easing out
			const double EndWorldTime = FMath::Min(Time + ModifierFragment.EaseOutOffset + ModifierFragment.EaseOutDuration, TimerFragment.EndTime);
			TimerFragment.SetEndTime(EndWorldTime);

			UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::EaseOut: Requesting ease-out.", *verse::Modifiers::NetModeToString(this));
		}
		else
		{
			UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::EaseOut: No valid entity.", *verse::Modifiers::NetModeToString(this));
		}
	}
}

void easing_modifier::OnRep_Target()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: easing_modifier::OnRep_Target: Target replicated.", *verse::Modifiers::NetModeToString(this));

	verse::modifier_stack* Stack = GetStack();
	if (Target.Get().GetObject().IsInitialized() && Stack)
	{
		if (IVerseModifierImplInterface* TargetImpl = Cast<IVerseModifierImplInterface>( Target->GetObject().Get()))
		{
			TargetImpl->BindToStack(Stack, GetCancelable());
		}
	}

	if (Stack)
	{
		Stack->NotifyModifierResourcesReady();
	}
}

void easing_modifier::NativeConstructInternal()
{
	BindToEntity();
}

}
