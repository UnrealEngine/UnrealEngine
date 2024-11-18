// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigVMCore/RigVMDispatchFactory.h"
#include "AnimNextExecuteContext.h"
#include "RigVMDispatch_CallObjectAccessorFunction.generated.h"

/** Synthetic dispatch injected by the compiler to get a value via an accessor UFunction, not user instantiated */
USTRUCT(meta = (Hidden, Category="Internal"))
struct ANIMNEXT_API FRigVMDispatch_CallObjectAccessorFunctionBase : public FRigVMDispatchFactory
{
	GENERATED_BODY()

	FRigVMDispatch_CallObjectAccessorFunctionBase();

	static inline const FLazyName ObjectName = FLazyName("Object");
	static inline const FLazyName FunctionName = FLazyName("Function");
	static inline const FLazyName ValueName = FLazyName("Value");

private:
	virtual UScriptStruct* GetExecuteContextStruct() const override { return FAnimNextExecuteContext::StaticStruct(); }
	virtual FName GetArgumentNameForOperandIndex(int32 InOperandIndex, int32 InTotalOperands) const override;
	virtual void RegisterDependencyTypes_NoLock(FRigVMRegistry_NoLock& InRegistry) const override;
	virtual const TArray<FRigVMTemplateArgumentInfo>& GetArgumentInfos() const override;
	virtual FRigVMTemplateTypeMap OnNewArgumentType(const FName& InArgumentName, TRigVMTypeIndex InTypeIndex) const override;
	virtual bool IsSingleton() const override { return true; }
};

/** Script function specialization of FRigVMDispatch_CallObjectAccessorFunctionBase */
USTRUCT(meta = (Hidden, DisplayName = "Call Native Function"))
struct ANIMNEXT_API FRigVMDispatch_CallObjectAccessorFunctionNative : public FRigVMDispatch_CallObjectAccessorFunctionBase
{
	GENERATED_BODY()

	FRigVMDispatch_CallObjectAccessorFunctionNative();

private:
	virtual FRigVMFunctionPtr GetDispatchFunctionImpl(const FRigVMTemplateTypeMap& InTypes) const override
	{
		return &FRigVMDispatch_CallObjectAccessorFunctionNative::Execute;
	}
	static void Execute(FRigVMExtendedExecuteContext& InContext, FRigVMMemoryHandleArray Handles, FRigVMPredicateBranchArray RigVMBranches);
};

/** Script function specialization of FRigVMDispatch_CallObjectAccessorFunctionBase */
USTRUCT(meta = (Hidden, DisplayName = "Call Script Function"))
struct ANIMNEXT_API FRigVMDispatch_CallObjectAccessorFunctionScript : public FRigVMDispatch_CallObjectAccessorFunctionBase
{
	GENERATED_BODY()

	FRigVMDispatch_CallObjectAccessorFunctionScript();

private:
	virtual FRigVMFunctionPtr GetDispatchFunctionImpl(const FRigVMTemplateTypeMap& InTypes) const override
	{
		return &FRigVMDispatch_CallObjectAccessorFunctionScript::Execute;
	}
	static void Execute(FRigVMExtendedExecuteContext& InContext, FRigVMMemoryHandleArray Handles, FRigVMPredicateBranchArray RigVMBranches);
};