// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/AnimNextAnimationGraph_EditorData.h"

#include "AnimNextStateTree_EditorData.generated.h"

struct FStateTreeEditorNode;
class UAnimNextStateTree;
class UStateTreeState;

UCLASS()
class UAFSTATETREEUNCOOKEDONLY_API UAnimNextStateTree_EditorData : public UUAFAnimGraph_EditorData
{
	GENERATED_BODY()
	
protected:
	virtual TSubclassOf<UAssetUserData> GetAssetUserDataClass() const override;

	friend class UAnimNextStateTreeFactory;
	friend class UAnimNextStateTreeTreeEditorData;

	// IRigVMClientHost interface
	virtual void RecompileVM() override;
	
	// UUAFRigVMAssetEditorData interface
	virtual TConstArrayView<TSubclassOf<UUAFRigVMAssetEntry>> GetEntryClasses() const override;
	virtual TConstArrayView<EUAFVariableScope> GetAllowedVariableScopes() const override;
	virtual void OnPreCompileAsset(FRigVMCompileSettings& InSettings) override;
	virtual void ForEachBindingProperty(const UStruct* InMatchType, UE::UAF::UncookedOnly::FBindableVisitor InVisitor) const override;
	virtual bool MutateBindableAtSite(const UE::UAF::UncookedOnly::FUAFBindingSite& InSite, TFunctionRef<void(FBindableValueBase*)> InMutate, bool bSetupUndoRedo) override;
	virtual void OnPreCompileGetProgrammaticGraphs(const FRigVMCompileSettings& InSettings, FAnimNextGetGraphCompileContext& OutCompileContext) override;
	virtual void OnPostCompileVariables(const FRigVMCompileSettings& InSettings, const FAnimNextGetVariableCompileContext& InCompileContext) override;
	virtual void ValidateOtherVariableReferences(const FAnimNextRigVMAssetCompileContext& InContext) const override;

private:
	// Updates a Set Variable task's value to its variable's current name and type.
	// A native struct's variable also gives the value its editor metadata.
	// A task whose value isn't set up is left alone, so its compile reports it.
	// InOwner is the state or editor data that holds the task, and is modified before the value changes, so undo restores the value.
	// Other nodes are left alone.
	static void UpdateSetVariableTask(FStateTreeEditorNode& InNode, UObject& InOwner);

	// Reports a Set Variable task whose variable can't be written from InAsset, this editor data's asset.
	// InState is null for a global task.
	void ValidateSetVariableTask(const FAnimNextRigVMAssetCompileContext& InContext, const UAnimNextStateTree& InAsset, const FStateTreeEditorNode& InNode, UStateTreeState* InState) const;

	// Property bag that forms the root parameters. Consists of all combined variables from shared variable assets/structs.
	UPROPERTY()
	FInstancedPropertyBag CombinedVariablesPropertyBag;
};