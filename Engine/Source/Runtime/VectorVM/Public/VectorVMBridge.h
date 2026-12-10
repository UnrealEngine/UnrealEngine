// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "VectorVM.h"

struct FVectorVMOptimizedProgram;

namespace VectorVM
{

#if WITH_EDITORONLY_DATA
namespace Optimizer
{
	struct FVectorVMOptimizerContext;
}
#endif // WITH_EDITORONLY_DATA

namespace Runtime
{
	struct FVectorVMRuntimeContext;
}

namespace Bridge
{

#if WITH_EDITORONLY_DATA
	VECTORVM_API void FreezeOptimizerContext(const Optimizer::FVectorVMOptimizerContext& Context, TArray<uint8>& ContextData);

	/**
	 * Freezes a program that a shader format already optimized (FVectorVMCompilationOutput::bIsOptimized) into the
	 * same context data layout FreezeOptimizerContext writes. ExtFnTable and HashId are the values the caller would pass
	 * to OptimizeVectorVMScript. Fails, leaving ContextData empty, when the external function table does not match the
	 * one the program was built for or the result does not pass VerifyContextData.
	 */
	VECTORVM_API bool FreezeOptimizedProgram(const FVectorVMOptimizedProgram& Program, TConstArrayView<FVectorVMExtFunctionData> ExtFnTable, uint64 HashId, TArray<uint8>& ContextData, FString* OutError = nullptr);

	/** Freezes as above, then empties Program, which is no longer needed whether or not the freeze succeeded. */
	VECTORVM_API bool FreezeOptimizedProgram(FVectorVMOptimizedProgram&& Program, TConstArrayView<FVectorVMExtFunctionData> ExtFnTable, uint64 HashId, TArray<uint8>& ContextData, FString* OutError = nullptr);
#endif // WITH_EDITORONLY_DATA

	VECTORVM_API void ThawRuntimeContext(TConstArrayView<uint8> ContextData, Runtime::FVectorVMRuntimeContext& Context);

	/**
	 * Checks that context data is safe to run: the tables fit in the buffer, the counts agree with each other, and every
	 * instruction decodes inside the bytecode with register operands inside the register table and writes going only to
	 * temp or output registers. AllocVectorVMState runs it unless the caller says it already did; the freeze functions
	 * run it on what they write.
	 * Returns false and describes the first problem in OutError when the data would make the runtime read or write out
	 * of bounds.
	 */
	VECTORVM_API bool VerifyContextData(TConstArrayView<uint8> ContextData, FString* OutError = nullptr);

} // VectorVM::Bridge

} // VectorVM