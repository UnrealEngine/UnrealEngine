// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigVMCore/RigVMStruct.h"
#include "RigVMFunction_ControlFlow.generated.h"

/*
 * The base class for all control flow nodes
 */
USTRUCT(meta=(Abstract, Category="Execution", NodeColor = "0, 0, 0, 1", DocumentationPolicy = "Strict"))
struct FRigVMFunction_ControlFlowBase : public FRigVMStruct
{
	GENERATED_BODY()
};

/**
 * Executes either the True or False branch based on the condition
 */
USTRUCT(meta = (DisplayName = "Branch", Keywords = "If"))
struct FRigVMFunction_ControlFlowBranch : public FRigVMFunction_ControlFlowBase
{
	GENERATED_BODY()

	FRigVMFunction_ControlFlowBranch()
	{
		Condition = false;
		BlockToRun = NAME_None;
	}

	RIGVM_METHOD()
	RIGVM_API virtual void Execute();

	virtual const TArray<FName>& GetControlFlowBlocks_Impl() const override
	{
		static const TArray<FName> Blocks = {
			GET_MEMBER_NAME_CHECKED(FRigVMFunction_ControlFlowBranch, True),
			GET_MEMBER_NAME_CHECKED(FRigVMFunction_ControlFlowBranch, False),
			ForLoopCompletedPinName
		};
		return Blocks;
	}

	// The input execution pin to hook up to the graph
	UPROPERTY(meta=(Input, DisplayName="Execute"))
	FRigVMExecuteContext ExecuteContext;

	// The condition based on which to pick between the True and False branches
	UPROPERTY(meta=(Input))
	bool Condition;

	// The branch to run if the condition is True
	UPROPERTY(meta=(Output))
	FRigVMExecuteContext True;

	// The branch to run if the condition is False
	UPROPERTY(meta=(Output))
	FRigVMExecuteContext False;

	// The execute flow to run when the True or False branch is complete
	UPROPERTY(meta=(Output))
	FRigVMExecuteContext Completed;

	// The internal block to run as the node progresses
	UPROPERTY(meta=(Singleton))
	FName BlockToRun;
};
