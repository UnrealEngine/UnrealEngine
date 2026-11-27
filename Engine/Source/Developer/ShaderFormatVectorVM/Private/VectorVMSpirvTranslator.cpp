// Copyright Epic Games, Inc. All Rights Reserved.

#include "VectorVMSpirvTranslator.h"

#include "ShaderFormatVectorVM.h"
#include "VectorVMIR.h"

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
	return true;
}
