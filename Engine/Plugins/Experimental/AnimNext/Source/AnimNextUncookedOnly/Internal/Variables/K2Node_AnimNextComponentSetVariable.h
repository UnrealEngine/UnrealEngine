// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "K2Node_CallFunction.h"
#include "K2Node_AnimNextComponentSetVariable.generated.h"

/** A custom node that supports SetVariable functionality */
UCLASS(MinimalAPI)
class UK2Node_AnimNextComponentSetVariable : public UK2Node_CallFunction
{
	GENERATED_BODY()

public:
	ANIMNEXTUNCOOKEDONLY_API UK2Node_AnimNextComponentSetVariable();

private:
	// //~ Begin UEdGraphNode Interface.
	ANIMNEXTUNCOOKEDONLY_API virtual void ReconstructNode() override;
	ANIMNEXTUNCOOKEDONLY_API virtual void PinDefaultValueChanged(UEdGraphPin* Pin) override;
	// //~ End UEdGraphNode Interface.

	//~ Begin K2Node Interface
	ANIMNEXTUNCOOKEDONLY_API virtual void GetMenuActions(FBlueprintActionDatabaseRegistrar& InActionRegistrar) const override;
	ANIMNEXTUNCOOKEDONLY_API virtual void ValidateNodeDuringCompilation(FCompilerResultsLog& MessageLog) const override;
	ANIMNEXTUNCOOKEDONLY_API virtual void PreloadRequiredAssets() override;
	//~ End K2Node Interface

	void CachePinType();
	void PropagateCachedTypeToPin();

	// Cached type of the pin used for regenerating after wildcard is reconstructed
	UPROPERTY()
	FEdGraphPinType CachedPinType;
};
