// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "K2Node_SubsonicParameterNodeBase.h"

#include "K2Node_SetSubsonicExecutorParameters.generated.h"

class FKismetCompilerContext;
class UEdGraphPin;
class UK2Node_CallFunction;

namespace UE::Subsonic::Editor
{
	// Custom K2Node that writes the executor-scope parameter store on a
	// USubsonicEventCollectionExecutor. That store overrides the bound Collection's parameters -- and
	// any the Collection inherits -- for every event the executor subsequently fires.
	//
	// The parameter surface is the Collection's effective PUBLIC COLLECTION-LEVEL parameters (locally
	// authored plus inherited). Event-level parameters are deliberately absent: those sit above the
	// executor in the overlay order (Event Instance > Event Definition > Executor > Collection >
	// Ancestors), so an executor-scope write could never override one.
	UCLASS()
	class UK2Node_SetSubsonicExecutorParameters : public UK2Node_SubsonicParameterNodeBase
	{
		GENERATED_BODY()

	public:
		//~ Begin UEdGraphNode Interface
		virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
		virtual FText GetTooltipText() const override;
		//~ End UEdGraphNode Interface

		//~ Begin UK2Node Interface
		virtual FText GetMenuCategory() const override;
		//~ End UK2Node Interface

		//~ Begin UK2Node_SubsonicParameterNodeBase Interface
		virtual FText GetNodeDisplayLabel() const override;
		virtual FText GetParameterSourceDescription() const override;
		//~ End UK2Node_SubsonicParameterNodeBase Interface

		// Merge / Replace pin, present in both layouts.
		UEdGraphPin* GetModePin() const;

	protected:
		//~ Begin UK2Node_SubsonicParameterNodeBase Interface
		virtual void BindExpansionArguments(FKismetCompilerContext& CompilerContext, UK2Node_CallFunction& CallNode) override;
		virtual TArray<FSubsonicParameterSignature> ComputeResolvedParameters() const override;
		virtual void CreateNodeSpecificPins() override;
		virtual void CreateUnresolvedLayoutPins() override;
		virtual const UFunction* GetExpansionFunction() const override;
		virtual FText GetTargetPinTooltip() const override;
		virtual bool ShouldEmitParameterPin(const UEdGraphPin& Pin) const override;
		//~ End UK2Node_SubsonicParameterNodeBase Interface
	};
} // namespace UE::Subsonic::Editor
