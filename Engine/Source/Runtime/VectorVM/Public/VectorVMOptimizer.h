// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/Guid.h"
#include "VectorVM.h"

#if WITH_EDITORONLY_DATA

struct FVectorVMExtFunctionData;

namespace VectorVM::Optimizer
{
	struct FVectorVMOptimizerContext;

	/** Change whenever OptimizeVectorVMScript produces different output for the same bytecode; caches of optimizer output key on it. */
	extern VECTORVM_API const FGuid OptimizerVersion;

	VECTORVM_API FVectorVMOptimizerContext* AllocOptimizerContext();
	VECTORVM_API void FreeOptimizerContext(FVectorVMOptimizerContext* Context);

	VECTORVM_API uint32 OptimizeVectorVMScript(const uint8* Bytecode, int BytecodeLen, FVectorVMExtFunctionData* ExtFnIOData, int NumExtFns, FVectorVMOptimizerContext* OptContext, uint64 HashId, uint32 Flags); //OutContext must be zeroed except the Init struct
	VECTORVM_API void GenerateHumanReadableScript(const FVectorVMOptimizerContext& Context, FString& VMScript);

} // VectorVM

#endif
