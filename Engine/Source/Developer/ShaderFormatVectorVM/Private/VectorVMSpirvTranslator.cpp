// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VectorVMSpirvTranslator.h"

#include "ShaderFormatVectorVM.h"
#include "VectorVMIR.h"
#include "VectorVMIRFinalize.h"

bool TranslateSpirvToVectorVM(
	TArrayView<const uint32> Spirv,
	const FShaderCompilerInput& Input,
	FVectorVMCompilationOutput& OutOutput,
	const TArray<TPair<FString, uint32>>* DeclaredCbufferLayout,
	const TMap<FString, uint32>* DeclaredMemberCStructOffsets)
{
	FIrModule Module;
	FString Errors;
	if (!VectorVMSpirvToIR(Spirv, Input, Module, Errors, DeclaredCbufferLayout, DeclaredMemberCStructOffsets))
	{
		OutOutput.Errors = MoveTemp(Errors);
		return false;
	}

	VectorVMIRRunPasses(Module);

	if (!VectorVMIRCodegen(Module, OutOutput))
	{
		return false;
	}

	// Assembly text reads FIrNode::AllocatedReg, so it must follow codegen.
	VectorVMIRAssembly(Module, OutOutput);

	// Produce the optimized program so the caller can skip VectorVM::Optimizer. If this fails the compiler bytecode is
	// still valid and the caller optimizes it as before, so it is not a compile error.
	FString FinalizeError;
	if (!VectorVMIRFinalize(Module, OutOutput, FinalizeError))
	{
		OutOutput.FinalizeError = MoveTemp(FinalizeError);
	}
	return true;
}
