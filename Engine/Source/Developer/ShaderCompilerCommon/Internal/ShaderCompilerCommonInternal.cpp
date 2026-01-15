// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderCompilerCommonInternal.h"
#include "HlslParserInternal.h"


namespace UE::ShaderCompilerCommon
{

bool RemoveUnusedOutputs(
	const FShaderCompilerInput& CompilerInput,
	FShaderCompilerOutput& CompilerOutput,
	FString& InOutSourceCode,
	FString& InOutEntryPoint,
	TConstArrayView<FStringView> InUsedOutputs,
	TConstArrayView<FStringView> InExceptions,
	TConstArrayView<UE::HlslParser::FScopedDeclarations> InScopedDeclarations)
{
	TArray<FString> HlslParserErrors;
	if (!UE::HlslParser::RemoveUnusedOutputs(InOutSourceCode, InUsedOutputs, InExceptions, InScopedDeclarations, InOutEntryPoint, HlslParserErrors))
	{
		CompilerOutput.bInterpolatorRemovalFailed = true;
		CompilerOutput.Errors.Add(FShaderCompilerError(FString::Printf(TEXT("Failed to remove unused outputs from shader: %s"), *CompilerInput.GenerateShaderName())));
		for (FString& Error : HlslParserErrors)
		{
			CompilerOutput.Errors.Add(FShaderCompilerError(MoveTemp(Error)));
		}
		return false;
	}
	else
	{
		// Unused interpolators were removed, so HlslParser generated new HLSL with a new entry point that wraps the original entry point.
		CompilerOutput.ModifiedShaderSource = InOutSourceCode;
		CompilerOutput.ModifiedEntryPointName = InOutEntryPoint;
		return true;
	}
}

bool RemoveUnusedInputs(
	const FShaderCompilerInput& CompilerInput,
	FShaderCompilerOutput& CompilerOutput,
	FStringView InSourceCode,
	FStringView InEntryPointName,
	TConstArrayView<FString> InUsedInputs,
	TConstArrayView<UE::HlslParser::FScopedDeclarations> InScopedDeclarations)
{
	TArray<FString> HlslParserErrors;
	FString ModifiedSourceCode(InSourceCode);
	FString ModifiedEntryPoint(InEntryPointName);
	const TArray<FStringView> InUsedInputsView(MakeArrayView(InUsedInputs));
	if (!UE::HlslParser::RemoveUnusedInputs(ModifiedSourceCode, InUsedInputsView, InScopedDeclarations, ModifiedEntryPoint, HlslParserErrors))
	{
		CompilerOutput.bInterpolatorRemovalFailed = true;
		CompilerOutput.Errors.Add(FShaderCompilerError(FString::Printf(TEXT("Failed to remove unused inputs from shader: %s"), *CompilerInput.GenerateShaderName())));
		for (FString& Error : HlslParserErrors)
		{
			CompilerOutput.Errors.Add(FShaderCompilerError(MoveTemp(Error)));
		}
		return false;
	}
	else
	{
		// Unused interpolators were removed, so HlslParser generated new HLSL with a new entry point that wraps the original entry point.
		CompilerOutput.ModifiedShaderSource = MoveTemp(ModifiedSourceCode);
		CompilerOutput.ModifiedEntryPointName = MoveTemp(ModifiedEntryPoint);
		return true;
	}
}

#if PLATFORM_WINDOWS
class FDxcMalloc final : public IMalloc
{
	std::atomic<ULONG> RefCount{ 1 };

public:

	// IMalloc

	void* STDCALL Alloc(SIZE_T cb) override
	{
		cb = FMath::Max(SIZE_T(1), cb);
		return FMemory::Malloc(cb);
	}

	void* STDCALL Realloc(void* pv, SIZE_T cb) override
	{
		cb = FMath::Max(SIZE_T(1), cb);
		return FMemory::Realloc(pv, cb);
	}

	void STDCALL Free(void* pv) override
	{
		return FMemory::Free(pv);
	}

	SIZE_T STDCALL GetSize(void* pv) override
	{
		return FMemory::GetAllocSize(pv);
	}

	int STDCALL DidAlloc(void* pv) override
	{
		return 1; // assume that all allocation queries coming from DXC belong to our allocator
	}

	void STDCALL HeapMinimize() override
	{
		// nothing
	}

	// IUnknown

	ULONG STDCALL AddRef() override
	{
		return ++RefCount;
	}

	ULONG STDCALL Release() override
	{
		check(RefCount > 0);
		return --RefCount;
	}

	HRESULT STDCALL QueryInterface(REFIID iid, void** ppvObject) override
	{
		checkNoEntry(); // We do not expect or support QI on DXC allocator replacement
		return ERROR_NOINTERFACE;
	}
};

IMalloc* GetDxcMalloc()
{
	static FDxcMalloc Instance;
	return &Instance;
}
#endif // PLATFORM_WINDOWS

} // UE::ShaderCompilerCommon

