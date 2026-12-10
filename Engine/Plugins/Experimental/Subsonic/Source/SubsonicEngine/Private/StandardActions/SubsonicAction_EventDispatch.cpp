// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StandardActions/SubsonicAction_EventDispatch.h"

#include "Containers/UnrealString.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "StandardDataStores/SubsonicEventDispatchDataStore.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicCoreLog.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "SubsonicValidation.h"

#define LOCTEXT_NAMESPACE "SubsonicActions"


namespace UE::Subsonic
{
	namespace EventDispatchActionPrivate
	{
		enum class EOverrideSupport : uint8
		{
			Supported,

			// The event defines no parameter of the override's name.
			Undefined,

			// The event's parameter is Private, which cooked builds strip.
			Private,

			// The event's parameter is of another type.
			TypeMismatch
		};

		// Whether Event takes the override Desc describes as an Event Instance value. Anything bound to the event's
		// parameter must read the override as it reads the parameter, and GetParameter reads through a pointer without
		// converting, so the types must match, except that an object may be of a subclass of the parameter's class.
		EOverrideSupport GetOverrideSupport(const Core::FSubsonicEvent& Event, const FPropertyBagPropertyDesc& Desc)
		{
			const FSubsonicParameterStore& EventParameters = Event.GetParameters();
			const FPropertyBagPropertyDesc* EventDesc = EventParameters.FindPropertyDescByName(Desc.Name);
			if (!EventDesc || !EventDesc->CachedProperty || !Desc.CachedProperty)
			{
				return EOverrideSupport::Undefined;
			}

#if WITH_EDITORONLY_DATA
			// Cooked builds have stripped a Private parameter, so there the lookup above has already turned it away.
			if (EventParameters.GetMemberAccess(Desc.Name) != ESubsonicMemberAccess::Public)
			{
				return EOverrideSupport::Private;
			}
#endif // WITH_EDITORONLY_DATA

			if (Desc.CachedProperty->SameType(EventDesc->CachedProperty))
			{
				return EOverrideSupport::Supported;
			}

			const FObjectPropertyBase* OverrideObject = CastField<FObjectPropertyBase>(Desc.CachedProperty);
			const FObjectPropertyBase* ParameterObject = CastField<FObjectPropertyBase>(EventDesc->CachedProperty);
			const bool bIsSubclass = OverrideObject && ParameterObject
				&& OverrideObject->GetClass() == ParameterObject->GetClass()
				&& OverrideObject->PropertyClass && OverrideObject->PropertyClass->IsChildOf(ParameterObject->PropertyClass);
			return bIsSubclass ? EOverrideSupport::Supported : EOverrideSupport::TypeMismatch;
		}

		// Finds the event as ExecuteEvent does: across the effective set in the editor, in the local storage cooked
		// builds flattened inheritance into otherwise.
		const Core::FSubsonicEvent* FindEvent(const Core::FSubsonicExecutor& InExecutor, FName EventName)
		{
			if (const Core::FSubsonicEventCollectionDefinition* Definition = InExecutor.GetCollection())
			{
#if WITH_EDITOR
				return Definition->FindEffectiveEvent(EventName);
#else // !WITH_EDITOR
				return Definition->FindEvent(EventName);
#endif // !WITH_EDITOR
			}

			return nullptr;
		}

		// Builds the Event Instance store forwarded to EventName from Overrides, dropping, with a warning, each
		// override the event does not support.
		FSubsonicParameterStore MakeForwardedParameters(const Core::FSubsonicExecutor& InExecutor, FName EventName, FInstancedPropertyBag Overrides)
		{
			FSubsonicParameterStore Forwarded;

			// ExecuteEvent reports an event it cannot find.
			const UPropertyBag* OverridesStruct = Overrides.GetPropertyBagStruct();
			const Core::FSubsonicEvent* Event = FindEvent(InExecutor, EventName);
			if (!OverridesStruct || !Event)
			{
				return Forwarded;
			}

			TArray<FName> Unsupported;
			for (const FPropertyBagPropertyDesc& Desc : OverridesStruct->GetPropertyDescs())
			{
				if (GetOverrideSupport(*Event, Desc) != EOverrideSupport::Supported)
				{
					Unsupported.Add(Desc.Name);
				}
			}

			if (!Unsupported.IsEmpty())
			{
				UE_LOGF(LogSubsonic, Warning, "Delay Event dropped parameter overrides that event '%ls' does not define as Public parameters of the same type: %ls.",
					*EventName.ToString(), *FString::JoinBy(Unsupported, TEXT(", "), [](FName Name) { return Name.ToString(); }));
				Overrides.RemovePropertiesByName(Unsupported);
			}

			Forwarded.MergeFrom(Overrides);
			return Forwarded;
		}
	} // namespace EventDispatchActionPrivate

	void FSubsonicEventAction_DelayEvent::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicEventAction_DelayEvent::Execute);

		using namespace UE::Subsonic::Core;

		static const FName EventNamePropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_DelayEvent, EventName);
		static const FName DelayPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_DelayEvent, Delay);
		static const FName ParameterOverridesPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_DelayEvent, ParameterOverrides);

		const FName* ResolvedEventName = GetParameter<FName>(InContext, EventNamePropName);
		if (!ResolvedEventName || ResolvedEventName->IsNone())
		{
			return;
		}

		const float ResolvedDelay = ResolveParameter<float>(InContext, DelayPropName);

		// Resolved now, while this event's parameter stores are in reach, so a delayed event receives the values this one carried.
		FSubsonicParameterStore ForwardedParameters;
		if (ParameterOverrides.Parameters.GetNumPropertiesInBag() > 0)
		{
			ForwardedParameters = EventDispatchActionPrivate::MakeForwardedParameters(InExecutor, *ResolvedEventName,
				ResolveParameter<FSubsonicEventParameterOverrides>(InContext, ParameterOverridesPropName).Parameters);
		}

		const FExecutorScopeKey ScopeKey(InExecutor);
		if (USubsonicEventDispatchDataStore* DispatchDataStore = FindDeviceSubsystem<USubsonicEventDispatchDataStore>(ScopeKey))
		{
			if (ResolvedDelay > 0.0f)
			{
				DispatchDataStore->ScheduleDelayedEventByName(ScopeKey, DelayName, *ResolvedEventName, MoveTemp(ForwardedParameters), ResolvedDelay, InExecutor.AsWeak());
			}
			else if (!DispatchDataStore->ExecuteWithCycleGuard(InExecutor, *ResolvedEventName, ForwardedParameters))
			{
				UE_LOGF(LogSubsonic, Warning, "Cycle detected: delayed execution of event '%ls' caused re-entrant dispatch. Skipping execution.", *ResolvedEventName->ToString());
			}
		}
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_DelayEvent::GetDisplayInfo() const
	{
		if (!DelayName.IsNone())
		{
			if (!EventName.IsNone())
			{
				return FText::Format(LOCTEXT("DelayEvent_DisplayInfoFormat", "{0} ({1}, {2}s)"),
					FText::FromName(DelayName),
					FText::FromName(EventName),
					FText::AsNumber(Delay));
			}

			return FText::FromName(DelayName);
		}

		return Super::GetDisplayInfo();
	}

	void FSubsonicEventAction_DelayEvent::InitializeDefaultName(const UScriptStruct* ActionStruct, FName BaseName)
	{
		DelayName = *FString::Printf(TEXT("%s_Delay"), *BaseName.ToString());
	}

	void FSubsonicEventAction_DelayEvent::IsDataValid(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		using namespace EventDispatchActionPrivate;

		// A bound EventName names its event only at dispatch, where Execute drops what that event does not support.
		static const FName EventNamePropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_DelayEvent, EventName);
		const UPropertyBag* OverridesStruct = ParameterOverrides.Parameters.GetPropertyBagStruct();
		if (!OverridesStruct || EventName.IsNone() || !GetBoundParameterForProperty(EventNamePropName).IsNone())
		{
			return;
		}

		// An event this collection does not define may be one a collection inheriting it does, so there is nothing to check against.
		const Core::FSubsonicEvent* TargetEvent = Definition.FindEffectiveEvent(EventName);
		if (!TargetEvent)
		{
			return;
		}

		// The owning event name and action index are stamped onto each finding by Validation::ValidateDefinition.
		for (const FPropertyBagPropertyDesc& Desc : OverridesStruct->GetPropertyDescs())
		{
			const EOverrideSupport Support = GetOverrideSupport(*TargetEvent, Desc);
			if (Support == EOverrideSupport::Supported)
			{
				continue;
			}

			FText Message;
			switch (Support)
			{
				case EOverrideSupport::Undefined:
				{
					Message = FText::Format(LOCTEXT("DelayEvent_OverrideUndefined", "Delay Event forwards parameter '{0}', which event '{1}' does not define, so it is dropped."),
						FText::FromName(Desc.Name), FText::FromName(EventName));
					break;
				}

				case EOverrideSupport::Private:
				{
					Message = FText::Format(LOCTEXT("DelayEvent_OverridePrivate", "Delay Event forwards parameter '{0}', which event '{1}' marks Private, so it is dropped. Only a Public parameter takes a value at runtime."),
						FText::FromName(Desc.Name), FText::FromName(EventName));
					break;
				}

				case EOverrideSupport::TypeMismatch:
				default:
				{
					const FPropertyBagPropertyDesc* EventDesc = TargetEvent->GetParameters().FindPropertyDescByName(Desc.Name);
					Message = FText::Format(LOCTEXT("DelayEvent_OverrideTypeMismatch", "Delay Event forwards parameter '{0}' as {1}, but event '{2}' defines it as {3}, so it is dropped."),
						FText::FromName(Desc.Name),
						FText::FromString(Desc.CachedProperty ? Desc.CachedProperty->GetCPPType() : FString()),
						FText::FromName(EventName),
						FText::FromString(EventDesc && EventDesc->CachedProperty ? EventDesc->CachedProperty->GetCPPType() : FString()));
					break;
				}
			}

			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
			{
				.Severity = Core::Validation::ESeverity::Warning,
				.Message = MoveTemp(Message),
				.ProducerId = "ActionConfig",
				.ParameterName = Desc.Name
			});
		}
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_DelayEvent_Cancel::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicEventAction_DelayEvent_Cancel::Execute);

		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		if (USubsonicEventDispatchDataStore* DispatchDataStore = FindDeviceSubsystem<USubsonicEventDispatchDataStore>(ScopeKey))
		{
			DispatchDataStore->CancelDelayedEventByName(ScopeKey, DelayName);
		}
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_DelayEvent_Cancel::GetDisplayInfo() const
	{
		if (!DelayName.IsNone())
		{
			return FText::FromName(DelayName);
		}

		return Super::GetDisplayInfo();
	}

	void FSubsonicEventAction_DelayEvent_Cancel::InitializeDefaultName(const UScriptStruct* ActionStruct, FName BaseName)
	{
		DelayName = *FString::Printf(TEXT("%s_Delay"), *BaseName.ToString());
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic

#undef LOCTEXT_NAMESPACE // SubsonicActions