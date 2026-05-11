// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/SubsonicAction_EventDispatch.h"

#include "StandardEventSubscribers/SubsonicEventDispatchSubscriber.h"
#include "SubsonicCoreLog.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"

#define LOCTEXT_NAMESPACE "SubsonicActions"


namespace UE::Subsonic
{
	void FSubsonicEventAction_DelayEvent::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const FSubsonicParameterStore& Parameters) const
	{
		if (!EventName.IsValid())
		{
			return;
		}

		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		if (USubsonicEventDispatchSubscriber* DispatchSubscriber = FindDeviceSubsystem<USubsonicEventDispatchSubscriber>(ScopeKey))
		{
			if (Delay > 0.0f)
			{
				DispatchSubscriber->ScheduleDelayedEventByName(ScopeKey, DelayName, EventName.GetTagName(), Delay, InExecutor.AsWeak());
			}
			else if (!DispatchSubscriber->ExecuteWithCycleGuard(InExecutor, EventName.GetTagName()))
			{
				UE_LOG(LogSubsonic, Warning, TEXT("Cycle detected: delayed execution of event '%s' caused re-entrant dispatch. Skipping execution."), *EventName.GetTagName().ToString());
			}
		}
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_DelayEvent::GetDisplayInfo() const
	{
		if (!DelayName.IsNone())
		{
			if (EventName.IsValid())
			{
				return FText::Format(LOCTEXT("DelayEvent_DisplayInfoFormat", "{0} ({1}, {2}s)"),
					FText::FromName(DelayName),
					FText::FromName(EventName.GetTagName()),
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
#endif // WITH_EDITOR

	void FSubsonicEventAction_DelayEvent_Cancel::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const FSubsonicParameterStore& Parameters) const
	{
		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		if (USubsonicEventDispatchSubscriber* DispatchSubscriber = FindDeviceSubsystem<USubsonicEventDispatchSubscriber>(ScopeKey))
		{
			DispatchSubscriber->CancelDelayedEventByName(ScopeKey, DelayName);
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