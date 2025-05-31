// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compilation/AnimNextRigVMAssetCompileContext.h"

#define UE_API ANIMNEXTUNCOOKEDONLY_API

/**
 * Struct holding temporary compilation info during function header population 
 */
struct FAnimNextGetFunctionHeaderCompileContext
{
	UE_API FAnimNextGetFunctionHeaderCompileContext(FAnimNextRigVMAssetCompileContext& InCompilerContext);

public:
	
	UE_API const TArray<FAnimNextProgrammaticFunctionHeader>& GetFunctionHeaders() const;
	UE_API TArray<FAnimNextProgrammaticFunctionHeader>& GetMutableFunctionHeaders();

protected:

	FAnimNextRigVMAssetCompileContext& CompilerContext;
};

#undef UE_API
