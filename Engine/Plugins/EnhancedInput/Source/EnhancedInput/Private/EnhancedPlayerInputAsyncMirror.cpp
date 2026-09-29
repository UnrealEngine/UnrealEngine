// Copyright Epic Games, Inc. All Rights Reserved.

#include "EnhancedPlayerInputAsyncMirror.h"

#include "DeepCopyPtrArray.h"
#include "EnhancedInputDeveloperSettings.h"
#include "EnhancedInputLibrary.h"
#include "EnhancedInputModule.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "InputTriggers.h"

void IEnhancedPlayerInputAsyncMirror::MirrorFromAuthoritative(const UEnhancedPlayerInput* SourcePlayerInput, UEnhancedInputUserSettings* UserSettings)
{
	if (SourcePlayerInput == nullptr)
	{
		return;
	}

	UEnhancedPlayerInput& MirrorPlayerInput = *CastChecked<UEnhancedPlayerInput>(this);

	// Copy the axis config (deadzone, inversion, and sensitivity per-axis settings)
	MirrorPlayerInput.AxisConfig = SourcePlayerInput->AxisConfig;
	MirrorPlayerInput.ForceRebuildingKeyMaps(/*bRestoreDefaults*/ false);

	// Copy over all IMC's
	TMap<TObjectPtr<const UInputMappingContext>, FAppliedInputContextData> MirroredContexts;
	UEnhancedInputLibrary::ForEachAppliedInputContext(SourcePlayerInput,
		[&MirroredContexts](const UInputMappingContext* Context, int32 Priority)
		{
			FAppliedInputContextData& ContextData = MirroredContexts.Add(Context);
			ContextData.Priority = Priority;
		});
	MirrorPlayerInput.SetAppliedInputContextData(MirroredContexts);

	// Copy the input mode so that we can ignore the correct keys as necessary
	if (GetDefault<UEnhancedInputDeveloperSettings>()->bEnableInputModeFiltering)
	{
		MirrorPlayerInput.SetCurrentInputMode(static_cast<const UEnhancedPlayerInput*>(SourcePlayerInput)->GetCurrentInputMode());
	}

	MirrorPlayerInput.RebuildControlMappings(UserSettings, EInputMappingRebuildType::Rebuild, /*bIgnoreAllPressedKeysUntilRelease*/ true);

	// Async inputs will not support debug exec bindings because those are game thread only. Make sure to empty them here on our mirror
	MirrorPlayerInput.DebugExecBindings.Empty();

	// Pre-populate the modifiers/triggers, which get re-instanced (DuplicateObject'd) in FindOrAddActionEventData 
	// if necessary, keeping all UObject creation on the game thread
	for (const TPair<TObjectPtr<const UInputAction>, FInjectedInput>& InjectionPair : GetContinuousInjectionStorage())
	{
		if (const UInputAction* Action = InjectionPair.Key)
		{
			MirrorPlayerInput.FindOrAddActionEventData(Action);
		}
	}

	UE_LOGF(LogEnhancedInput, Log, "Mirrored %d input context(s) from %ls -> %d enhanced key mappings on %ls.",
		MirroredContexts.Num(), *GetNameSafe(SourcePlayerInput), MirrorPlayerInput.GetEnhancedActionMappings().Num(), *MirrorPlayerInput.GetClass()->GetName());
}

void IEnhancedPlayerInputAsyncMirror::StartContinuousInjection(const UInputAction* Action, const FInputActionValue& Value, const TArray<UInputModifier*>& Modifiers, const TArray<UInputTrigger*>& Triggers)
{
	if (Action == nullptr)
	{
		return;
	}

	FInjectedInput& Injection = GetContinuousInjectionStorage().FindOrAdd(Action);
	Injection.RawValue = Value;
	UE::EnhancedInput::Private::DeepCopyPtrArray<UInputModifier>(Modifiers, Injection.Modifiers);
	UE::EnhancedInput::Private::DeepCopyPtrArray<UInputTrigger>(Triggers, Injection.Triggers);

	CastChecked<UEnhancedPlayerInput>(this)->FindOrAddActionEventData(Action);
}

void IEnhancedPlayerInputAsyncMirror::UpdateContinuousInjectionValue(const UInputAction* Action, const FInputActionValue& Value)
{
	if (FInjectedInput* Injection = GetContinuousInjectionStorage().Find(Action))
	{
		Injection->RawValue = Value;
	}
}

void IEnhancedPlayerInputAsyncMirror::StopContinuousInjection(const UInputAction* Action)
{
	GetContinuousInjectionStorage().Remove(Action);
}

void IEnhancedPlayerInputAsyncMirror::ApplyContinuousInjections()
{
	UEnhancedPlayerInput& MirrorPlayerInput = *CastChecked<UEnhancedPlayerInput>(this);
	for (const TPair<TObjectPtr<const UInputAction>, FInjectedInput>& InjectionPair : GetContinuousInjectionStorage())
	{
		if (const UInputAction* Action = InjectionPair.Key)
		{
			MirrorPlayerInput.InjectInputForAction(Action, InjectionPair.Value.RawValue, InjectionPair.Value.Modifiers, InjectionPair.Value.Triggers);
		}
	}
}
