// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "NiagaraTypes.h"

class UClass;
struct FNiagaraFunctionSignature;

namespace UE::Niagara::CustomCode
{
	struct FCompileResult
	{
		// The function body, written against the signature's pin names in the form a Custom Hlsl node holds, so the
		// translator binds pins and data interface calls exactly as it would for hand written hlsl.
		FString Hlsl;

		TArray<FText> Errors;
	};

	// An import line of the code, import Game.Folder.Function;: the object path it names, and the last part the code calls it by.
	struct FImport
	{
		FString Path;
		FString Alias;
	};

	// A function script the code imports, as the owning node resolved it.
	struct FImportedFunction
	{
		// The object path the import line names.
		FString Path;
		TArray<FNiagaraVariable> Inputs;
		TArray<FNiagaraVariableBase> Outputs;
		// Why code cannot call it, such as a script that is not a function, or empty.
		FString UnsupportedReason;
	};

	// The import lines at the top of the code, without compiling the rest. False with the reason when one is malformed, with
	// the lines before it still returned.
	bool ParseImports(FStringView Source, TArray<FImport>& OutImports, FText& OutError);

	// The import line for a script's object path, such as import Niagara.Functions.Math.Remap; or false with why no line can name it.
	bool GetImportLine(FStringView ObjectPath, FString& OutLine, FText& OutError);

	// How code calls an import, in the form data interface functions are listed in, and an example call naming each argument after its pin.
	void DescribeImportCall(const FImportedFunction& Function, FString& OutSignature, FString& OutExampleCall);

	// Whether code can pass a value of this type to or from an import: float, int and bool values of one to four components.
	bool CanImportPinType(const FNiagaraTypeDefinition& Type);

	/**
	 * Compiles a USL body against the signature of the node that owns it, and the functions its imports resolved to. Returns
	 * false and fills OutResult.Errors when the source is rejected; OutResult.Hlsl is then left empty. A call to an import is
	 * emitted under its alias, followed by Context, for the translator to replace with the generated function. Safe to call
	 * from any thread that may read the data interface CDOs named by the signature.
	 */
	bool CompileUsl(const FNiagaraFunctionSignature& Signature, FStringView Source, TConstArrayView<FImportedFunction> Imports, FCompileResult& OutResult);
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
