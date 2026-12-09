// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadencePossessedInputComponent.h"

#include "CadencePossessedInputSubsystem.h"
#include "Engine/World.h"
#include "EntityVerseEngineSubsystem.h"
#include "InputAction.h"
#include "IVersePredictsModule.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseInputEventsBase.h"

#include "Cadence.possessed_input_component.gen.ipp"

namespace verse
{
	POSSESSED_INPUT_COMPONENT_IMPL()

	TNonNullPtr<verse::input_events> possessed_input_component::GetInputEvents(TNonNullPtr<verse::input_action> ActionToBind)
	{
		const UInputAction* NativeInputAction = ActionToBind.Get()->Get<UInputAction>();
		if (!ensureAlwaysMsgf(NativeInputAction, TEXT("There can be no input events for a null input action. Does the input_action have an asset path (MakeAsset or the asset digest)?")))
		{
			return static_cast<verse::input_events*>(nullptr);
		}

		UWorld* World = GetWorld();
		UCadencePossessedInputSubsystem* Subsystem = World ? World->GetSubsystem<UCadencePossessedInputSubsystem>() : nullptr;
		ensureMsgf(Subsystem, TEXT("possessed_input_component used outside a game world; its input events will not be signaled."));

		if (UVerseInputEventsBase* Existing = Subsystem ? Subsystem->FindEvents(this, NativeInputAction) : nullptr)
		{
			return UE::CadenceSceneGraph::ToInputEvents(Existing);
		}

		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), this);
		TIfNoRuntimeError<TOptional<TNonNullPtr<verse::input_events>>> FunctionCallResult;
		switch (NativeInputAction->ValueType)
		{
		case EInputActionValueType::Boolean:
			FunctionCallResult = MakeLogicInputEvents(verse::FExecutionContext::GetActiveContext());
			break;
		case EInputActionValueType::Axis1D:
			FunctionCallResult = MakeFloatInputEvents(verse::FExecutionContext::GetActiveContext());
			break;
		/** 2D actions ride the vector3 events, as they do on player_input. */
		case EInputActionValueType::Axis2D:
		case EInputActionValueType::Axis3D:
			FunctionCallResult = MakeVector3InputEvents(verse::FExecutionContext::GetActiveContext());
			break;
		default:
			ensureMsgf(false, TEXT("Unknown value type:%d"), EnumToUnderlyingType(NativeInputAction->ValueType));
			break;
		}
		ensure(FunctionCallResult.GetNativeCallResult() == EVerseNativeCallResult::Valid);
		TNonNullPtr<verse::input_events>* InputEventsPtr = FunctionCallResult->GetPtrOrNull();
		check(InputEventsPtr);

		UVerseInputEventsBase* NewInstance = UE::CadenceSceneGraph::ToEventsBase(InputEventsPtr->Get());
		NewInstance->SetAssociatedInputAction(NativeInputAction);

		/** The container is the Predicts root and its five events the triggers; the module's possessed handler gives it an identity every client that sees this component can resolve. */
		VersePredicts().ServerAddEventTriggers(World, NewInstance, {
			NewInstance->GetActivationTriggeredEvent(),
			NewInstance->GetActivationCanceledEvent(),
			NewInstance->GetDetectionBeginEvent(),
			NewInstance->GetDetectionOngoingEvent(),
			NewInstance->GetDetectionEndEvent(),
		});

		if (Subsystem)
		{
			Subsystem->AddEvents(this, NativeInputAction, NewInstance);
		}
		return InputEventsPtr->Get();
	}
}
