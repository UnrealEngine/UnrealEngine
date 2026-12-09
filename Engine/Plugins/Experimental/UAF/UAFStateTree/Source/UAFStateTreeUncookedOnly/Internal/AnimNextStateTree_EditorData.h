// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Graph/AnimNextAnimationGraph_EditorData.h"

#include "AnimNextStateTree_EditorData.generated.h"

struct FStateTreeEditorNode;
class UStateTreeEditorData;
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
	virtual void ForEachOtherVariableReference(UE::UAF::UncookedOnly::FVariableReferenceVisitor InVisitor) const override;
	virtual bool SetVariableReferenceAtSite(const UE::UAF::UncookedOnly::FUAFVariableReferenceSite& InSite, const FAnimNextVariableReference& InNewRef, bool bSetupUndoRedo) override;
	virtual bool MutateBindableAtSite(const UE::UAF::UncookedOnly::FUAFBindingSite& InSite, TFunctionRef<void(FBindableValueBase*)> InMutate, bool bSetupUndoRedo) override;
	virtual bool MutateOutputBindableAtSite(const UE::UAF::UncookedOnly::FUAFBindingSite& InSite, TFunctionRef<void(FBindableOutputBase*)> InMutate, bool bSetupUndoRedo) override;
	virtual void OnPreCompileGetProgrammaticGraphs(const FRigVMCompileSettings& InSettings, FAnimNextGetGraphCompileContext& OutCompileContext) override;
	virtual void OnPostCompileVariables(const FRigVMCompileSettings& InSettings, const FAnimNextGetVariableCompileContext& InCompileContext) override;

private:
	// Updates a Set Variable task's value to its variable's current name and type.
	// A native struct's variable also gives the value its editor metadata.
	// A task whose value isn't set up is left alone, so its compile reports it.
	// InOwnerToModify is the state or editor data that holds the task, or null when the caller has already prepared it for the edit.
	// UpdateSetVariableTask modifies InOwnerToModify before the value changes, so undo restores the value.
	// Other nodes are left alone.
	static void UpdateSetVariableTask(FStateTreeEditorNode& InNode, UObject* InOwnerToModify);

	// Returns the State Tree editor data of this editor data's asset, or null.
	UStateTreeEditorData* GetStateTreeEditorData() const;

	// Property bag that forms the root parameters. Consists of all combined variables from shared variable assets/structs.
	UPROPERTY()
	FInstancedPropertyBag CombinedVariablesPropertyBag;
};