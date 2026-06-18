// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compilation/AnimNextGetFunctionHeaderCompileContext.h"

FAnimNextGetFunctionHeaderCompileContext::FAnimNextGetFunctionHeaderCompileContext(FAnimNextRigVMAssetCompileContext& InCompilerContext)
	: CompilerContext(InCompilerContext)
{
}

const TArray<FAnimNextProgrammaticFunctionHeader>& FAnimNextGetFunctionHeaderCompileContext::GetFunctionHeaders() const
{
	return CompilerContext.FunctionHeaders;
}

void FAnimNextGetFunctionHeaderCompileContext::AddUniqueFunctionHeader(const FAnimNextProgrammaticFunctionHeader& InFunctionHeader)
{
	CompilerContext.FunctionHeaders.AddUnique(InFunctionHeader);
}

const UUAFRigVMAssetEditorData* FAnimNextGetFunctionHeaderCompileContext::GetOwningAssetEditorData() const
{
	return CompilerContext.OwningAssetEditorData;
}

const TArray<FAnimNextFunctionReference>& FAnimNextGetFunctionHeaderCompileContext::GetBoundFunctions() const
{
	return CompilerContext.BoundFunctions;
}
