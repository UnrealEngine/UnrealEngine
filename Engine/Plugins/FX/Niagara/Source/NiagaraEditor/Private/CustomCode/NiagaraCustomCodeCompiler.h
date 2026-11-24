// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

class UClass;
struct FNiagaraFunctionSignature;
struct FNiagaraTypeDefinition;

namespace UE::Niagara::CustomCode
{
	struct FCompileResult
	{
		// The function body, written against the signature's pin names in the form a Custom Hlsl node holds, so the
		// translator binds pins and data interface calls exactly as it would for hand written hlsl.
		FString Hlsl;

		TArray<FText> Errors;
	};

	/**
	 * Compiles a USL body against the signature of the node that owns it. Returns false and fills OutResult.Errors when the
	 * source is rejected; OutResult.Hlsl is then left empty. Safe to call from any thread that may read the data interface
	 * CDOs named by the signature.
	 */
	bool CompileUsl(const FNiagaraFunctionSignature& Signature, FStringView Source, FCompileResult& OutResult);

	// Whether a pin of this type can be read or written by custom code. Data interfaces are allowed on inputs only.
	bool IsSupportedPinType(const FNiagaraTypeDefinition& Type);

	// Whether calling this data interface function changes data, so the call can neither be skipped nor made conditional.
	bool IsImpureDataInterfaceFunction(const UClass* DataInterfaceClass, const FNiagaraFunctionSignature& FunctionSignature);

	struct FFunctionInfo
	{
		// As custom code calls it, such as "Load(int X, out float4 Value)" or "floatN lerp(floatN A, floatN B, floatN Alpha)".
		FString Signature;
		bool bChangesData = false;
		// Why custom code cannot call it, or empty.
		FString UnsupportedReason;
		FString Description;
	};

	// The functions of a data interface class as custom code sees them, including those it cannot call.
	TArray<FFunctionInfo> GetDataInterfaceFunctions(const UClass* DataInterfaceClass);

	// The functions USL code can call without a data interface, such as lerp and ExecIndex.
	TArray<FFunctionInfo> GetGlobalFunctions();
}
