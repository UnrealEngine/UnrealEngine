// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BlueprintActionFilter.h"
#include "BlueprintFieldNodeSpawner.h"
#include "BlueprintNodeBinder.h"
#include "BlueprintNodeSpawner.h"
#include "CoreMinimal.h"
#include "Math/Vector2D.h"
#include "Templates/SubclassOf.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectGlobals.h"

#include "BlueprintPrivateFunctionNodeSpawner.generated.h"

class UEdGraph;
class UEdGraphNode;
class UFunction;
class UK2Node_CallFunction;
class UObject;
struct FBlueprintActionContext;

UCLASS(Transient)
class UBlueprintPrivateFunctionNodeSpawner final : public UBlueprintFieldNodeSpawner
{
	GENERATED_BODY()

public:
	static UBlueprintPrivateFunctionNodeSpawner* Create(const UFunction* Function);
	
private:
	UBlueprintPrivateFunctionNodeSpawner(const FObjectInitializer& ObjectInitializer);
	// UBlueprintNodeSpawner interface
	void Prime() override;
	FBlueprintActionUiSpec GetUiSpec(FBlueprintActionContext const& Context, FBindingSet const& Bindings) const override;
	UEdGraphNode* Invoke(UEdGraph* ParentGraph, FBindingSet const& Bindings, FVector2D const Location) const override;
	bool IsTemplateNodeFilteredOut(FBlueprintActionFilter const& Filter) const override;
	bool DoesRequireTemplateNode() const override { return false; }
	// End UBlueprintNodeSpawner interface

	// IBlueprintNodeBinder interface
	bool IsBindingCompatible(FBindingObject BindingCandidate) const override;
	bool CanBindMultipleObjects() const override;
	bool BindToNode(UEdGraphNode* Node, FBindingObject Binding) const override;
	// End IBlueprintNodeBinder interface

	UFunction const* GetFunction() const;
};
