// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EdGraph/NodeSpawners/RigVMEdGraphNodeSpawner.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMEdGraphInvokeEntryNodeSpawner.generated.h"

#define UE_API RIGVMEDITOR_API

class URigVMEdGraphNode;
class URigVMBlueprint;

UCLASS(MinimalAPI, Transient)
class URigVMEdGraphInvokeEntryNodeSpawner : public URigVMEdGraphNodeSpawner
{
	GENERATED_BODY()

public:

	static UE_API URigVMEdGraphInvokeEntryNodeSpawner* CreateForEntry(URigVMBlueprint* InBlueprint, const FName& InEntryName, const FText& InMenuDesc, const FText& InCategory, const FText& InTooltip);

	// UBlueprintNodeSpawner interface
	UE_API virtual void Prime() override;
	UE_API virtual FBlueprintNodeSignature GetSpawnerSignature() const override;
	UE_API virtual FBlueprintActionUiSpec GetUiSpec(FBlueprintActionContext const& Context, FBindingSet const& Bindings) const override;
	UE_API virtual UEdGraphNode* Invoke(UEdGraph* ParentGraph, FBindingSet const& Bindings, FVector2D const Location) const override;
	UE_API virtual bool IsTemplateNodeFilteredOut(FBlueprintActionFilter const& Filter) const override;
	// End UBlueprintNodeSpawner interface

private:

	/** The pin type we will spawn */
	TWeakObjectPtr<URigVMBlueprint> Blueprint;
	TWeakObjectPtr<URigVMGraph> GraphOwner;
	FName EntryName;

	friend class UEngineTestControlRig;
};

#undef UE_API
