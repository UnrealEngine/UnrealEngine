// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigUnit_AnimNextModuleEvents.h"
#include "RigUnit_AnimNextModuleEventDependencies.generated.h"

class URigVMController;
class URigVMNode;

UCLASS()
class UAnimNextAddDependencyMenuContext : public UObject
{
	GENERATED_BODY()
public:
	TObjectPtr<URigVMController> Controller = nullptr;
	TObjectPtr<URigVMNode> Node = nullptr;
};

USTRUCT(meta=(Hidden, Category="Dependencies", NodeColor="0, 1, 1", Keywords="Prerequisite,Subsequent,TickFunction"))
struct ANIMNEXT_API FRigUnit_AnimNextModuleDependenciesBase : public FRigUnit_AnimNextBase
{
	GENERATED_BODY()

	FRigUnit_AnimNextModuleDependenciesBase() = default;

	// FRigVMStruct interface
	virtual TArray<FRigVMUserWorkflow> GetSupportedWorkflows(const UObject* InSubject) const override;

	// The execution result
	UPROPERTY(EditAnywhere, DisplayName = "Execute", Category = "Events", meta = (Input, Output))
	FAnimNextExecuteContext ExecuteContext;
};

/** Adds execution dependencies between module events and other systems */
USTRUCT(meta=(DisplayName="Add Dependencies"))
struct ANIMNEXT_API FRigUnit_AnimNextModuleAddDependencies : public FRigUnit_AnimNextModuleDependenciesBase
{
	GENERATED_BODY()

	FRigUnit_AnimNextModuleAddDependencies() = default;

	RIGVM_METHOD()
	virtual void Execute() override;
};

/** Removes execution dependencies between module events and some systems */
USTRUCT(meta=(DisplayName="Remove Dependencies"))
struct ANIMNEXT_API FRigUnit_AnimNextModuleRemoveDependencies : public FRigUnit_AnimNextModuleDependenciesBase
{
	GENERATED_BODY()

	FRigUnit_AnimNextModuleRemoveDependencies() = default;

	RIGVM_METHOD()
	virtual void Execute() override;
};