// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "K2Node_AsyncAction.h"
#include "UObject/ObjectMacros.h"

#include "K2Node_GameplayMessageAsyncAction.generated.h"

#define UE_API GAMEPLAYMESSAGESEDITOR_API

class FBlueprintActionDatabaseRegistrar;

/**
 * Blueprint node which is spawned to handle the async logic for UAsyncAction_RegisterGameplayMessageReceiver
 */

UCLASS(MinimalAPI)
class UK2Node_GameplayMessageAsyncAction : public UK2Node_AsyncAction
{
	GENERATED_BODY()

	// UEdGraphNode interface
	UE_API virtual void PostReconstructNode() override;
	UE_API virtual void PinDefaultValueChanged(UEdGraphPin* ChangedPin) override;
	//End of UEdGraphNode interface
	
	// UK2Node interface
	UE_API virtual void GetMenuActions(FBlueprintActionDatabaseRegistrar& ActionRegistrar) const override;
	UE_API virtual void AllocateDefaultPins() override;
	// End of UK2Node interface

protected:
	UE_API virtual bool HandleDelegates(
		const TArray<FBaseAsyncTaskHelper::FOutputPinAndLocalVariable>& VariableOutputs, UEdGraphPin* ProxyObjectPin,
		UEdGraphPin*& InOutLastThenPin, UEdGraph* SourceGraph, FKismetCompilerContext& CompilerContext) override;

private:
	
	// Add the GetPayload flow to the end of the delegate handler's logic chain
	UE_API bool HandlePayloadImplementation(
		FMulticastDelegateProperty* CurrentProperty, const FBaseAsyncTaskHelper::FOutputPinAndLocalVariable& ProxyObjectVar, const FBaseAsyncTaskHelper::FOutputPinAndLocalVariable& PayloadVar,
		UEdGraphPin*& InOutLastActivatedThenPin, UEdGraph* SourceGraph, FKismetCompilerContext& CompilerContext);

	// Make sure the output Payload wildcard matches the input PayloadType 
	UE_API void RefreshOutputPayloadType();

	UE_API UEdGraphPin* GetPayloadPin() const;
	UE_API UEdGraphPin* GetPayloadTypePin() const;
};

#undef UE_API
