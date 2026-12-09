// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "EdGraph/EdGraphNodeUtils.h"
#include "K2Node_SubsonicParameterNodeBase.h"

#include "K2Node_ExecuteSubsonicEvent.generated.h"

class FCompilerResultsLog;
class FKismetCompilerContext;
class UEdGraphPin;
class UK2Node_CallFunction;

namespace UE::Subsonic::Editor
{
	// Shape information for a single public event on a Subsonic event collection.
	struct FSubsonicEventSignature
	{
		FName EventName;
		// Name shown in the dropdown. Currently identical to EventName, kept distinct so display
		// formatting can diverge from the stored key without touching call sites.
		FName DisplayName;
		TArray<FSubsonicParameterSignature> Parameters;
	};

	// Custom K2Node that replaces direct Blueprint calls to
	// USubsonicEventCollectionExecutor::ExecuteEvent with a UX that surfaces the bound Collection's
	// public events as a dropdown and reshapes into strongly-typed per-parameter pins for the selected
	// event.
	//
	// The parameter surface is the selected event's public EVENT-LEVEL parameters. Those sit at the top
	// of the overlay order, so a value supplied here outranks every other scope for that one call.
	UCLASS()
	class UK2Node_ExecuteSubsonicEvent : public UK2Node_SubsonicParameterNodeBase
	{
		GENERATED_BODY()

	public:
#if WITH_EDITORONLY_DATA
		// Event the node executes. Chosen from the events the bound Interface Collection defines.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (DisplayName = "Event"))
		FName SelectedEvent;
#endif // WITH_EDITORONLY_DATA

		//~ Begin UEdGraphNode Interface
		virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
		virtual FText GetTooltipText() const override;
		//~ End UEdGraphNode Interface

		//~ Begin UObject Interface
		virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
		//~ End UObject Interface

		//~ Begin UK2Node Interface
		virtual FText GetMenuCategory() const override;
		//~ End UK2Node Interface

		//~ Begin UK2Node_SubsonicParameterNodeBase Interface
		virtual FText GetNodeDisplayLabel() const override;
		virtual FText GetParameterSourceDescription() const override;
		virtual bool HasParameterSurface() const override;
		//~ End UK2Node_SubsonicParameterNodeBase Interface

		// Runtime event-name pin, present only in the unresolved layout.
		UEdGraphPin* GetEventPin() const;

		// The bound Interface Collection's public events, each with its public parameter signatures.
		// Empty when no Collection is bound.
		TArray<FSubsonicEventSignature> GetResolvedEvents() const;

	protected:
		//~ Begin UK2Node_SubsonicParameterNodeBase Interface
		virtual void BindExpansionArguments(FKismetCompilerContext& CompilerContext, UK2Node_CallFunction& CallNode) override;
		virtual TArray<FSubsonicParameterSignature> ComputeResolvedParameters() const override;
		virtual void CreateUnresolvedLayoutPins() override;
		virtual FPinSignatureDiagnostic DiagnoseParameterSource() const override;
		virtual const UFunction* GetExpansionFunction() const override;
		virtual FText GetTargetPinTooltip() const override;
		virtual void OnInterfaceCollectionRefreshed() override;
		virtual void OnInterfaceCollectionReplaced() override;
		virtual void OnParameterPinsChanged() override;
		virtual void ValidateNodeSpecific(FCompilerResultsLog& MessageLog) const override;
		//~ End UK2Node_SubsonicParameterNodeBase Interface

	private:
		FNodeTextCache CachedNodeTitle;
	};
} // namespace UE::Subsonic::Editor
