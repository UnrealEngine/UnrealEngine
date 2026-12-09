// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "StructUtils/PropertyBag.h"
#include "SubsonicEventCollection.h"

#include "SubsonicAction_EventDispatch.generated.h"


namespace UE::Subsonic
{
	namespace Core
	{
		// Forward Declarations
		struct FSubsonicExecutor;
	} // namespace Core

	// The values a Delay Event forwards to the event it executes. The bag sits in a UStruct of its own, rather
	// than being the action's member, so that a binding on one of its values ("ParameterOverrides.Parameters.<Name>")
	// applies when the action resolves the whole (see FSubsonicEventActionBase::ResolveParameter).
	USTRUCT()
	struct FSubsonicEventParameterOverrides
	{
		GENERATED_BODY()

		// Values keyed by the names of the event's parameters.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (
			IsPinTypeAccepted = "/Script/SubsonicEditor.SubsonicParameterBagSchema:IsPinTypeAccepted",
			PropertyBagSchemaClass = "/Script/SubsonicEditor.SubsonicParameterBagSchema"))
		FInstancedPropertyBag Parameters;
	};

	// Runs an event after a delay. A later Delay Event with the same Delay Name replaces it, and Cancel Delay Event
	// stops it.
	//~ Executes an event of the executor's collection after Delay seconds, or at once when Delay is not positive,
	//~ through FSubsonicExecutor::ExecuteEvent, which refuses a Private event. DelayName keys a pending execution
	//~ within its executor: a Delay Event of the same name replaces it, and a Cancel Delay Event drops it. An
	//~ immediate execution nested in another of the same executor is skipped as a cycle.
	//~
	//~ ParameterOverrides reach the event as its Event Instance store, outranking every other scope for that one
	//~ execution. They resolve, bindings included, when this action executes, so a delayed event receives the
	//~ values this event carried. The event takes only an override naming a Public parameter of the event's own
	//~ of that parameter's type, or for an object a subclass of its class: any other name would be ignored or would
	//~ shadow a parameter of the executor or collection, and any other type would not read as the parameter does.
	//~ Execute drops the rest with a warning. Validation flags them in the editor against the authored EventName;
	//~ a bound EventName names its event only at dispatch, and an event the collection does not define may be one a
	//~ collection inheriting it does, so neither is checked there.
	USTRUCT(MinimalAPI, DisplayName = "Delay Event", meta = (Category = "Event"))
	struct FSubsonicEventAction_DelayEvent : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_DelayEvent() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;
		virtual void InitializeDefaultName(const UScriptStruct* ActionStruct, FName BaseName) override;
		virtual void IsDataValid(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;
#endif // WITH_EDITOR

		// Identifier used to cancel or replace delay in progress.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Action", meta = (NoBinding))
		FName DelayName;

		// Event to execute after the given delay.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Action")
		FName EventName;

		// Seconds to wait. Zero or less runs the event at once.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Action", meta = (DisplayName = "Delay (sec)"))
		float Delay = 1.0f;

		// Values the event executes with, each named for a Public parameter of the event and of its type. They
		// outrank every other scope for that execution.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ShowOnlyInnerProperties))
		FSubsonicEventParameterOverrides ParameterOverrides;
	};

	USTRUCT(MinimalAPI, DisplayName = "Cancel Delay Event", meta = (Category = "Event"))
	struct FSubsonicEventAction_DelayEvent_Cancel : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_DelayEvent_Cancel() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;
		virtual void InitializeDefaultName(const UScriptStruct* ActionStruct, FName BaseName) override;
#endif // WITH_EDITOR

		// Identifier of the delay to cancel. Must match the Delay Name on the corresponding Delay Event action.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Action", meta = (NoBinding))
		FName DelayName = "Delay01";
	};
} // namespace UE::Subsonic