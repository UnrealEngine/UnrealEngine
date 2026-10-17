// Copyright Epic Games, Inc. All Rights Reserved.
//

#include "ShaderFormatVectorVM.h"
#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/IShaderFormatModule.h"
#include "ShaderBuildFunction.h"
#include "hlslcc.h"
#include "ShaderCompilerCommon.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"



extern bool CompileVectorVMShader(
	const FShaderCompilerInput& Input,
	const FShaderPreprocessOutput& PreprocessOutput,
	FShaderCompilerOutput& Output);

static FName NAME_VVM_1_0(TEXT("VVM_1_0"));
static constexpr FGuid UE_SHADER_VECTORVM_VER("1CE37345-2E28-45F3-A6F1-801CD19D9139");

/** Version for any code in this module that affects build function input/output in a way that is not covered by GetVersion. */
static constexpr FGuid UE_SHADER_VECTORVM_BUILD_VER("87D28E8B-C348-45EA-A97B-533BF8F5A504");

class FShaderFormatVectorVM : public UE::ShaderCompilerCommon::FBaseShaderFormat
{
	enum class VectorVMFormats : uint8
	{
		VVM_1_0,
	};

	void CheckFormat(FName Format) const
	{
		check(Format == NAME_VVM_1_0);
	}

public:
	virtual uint32 GetVersion(FName Format) const override
	{
		CheckFormat(Format);
		uint32 VVMVersion = 0;
		if (Format == NAME_VVM_1_0)
		{
			VVMVersion = (int32)VectorVMFormats::VVM_1_0;
		}
		else
		{
			check(0);
		}

		const uint16 Version = ((HLSLCC_VersionMinor & 0xff) << 8) | (VVMVersion & 0xff);

		uint32 Result = GetTypeHash(HLSLCC_VersionMinor);
		Result = HashCombine(Result, GetTypeHash(VVMVersion));
		Result = HashCombine(Result, GetTypeHash(UE_SHADER_VECTORVM_VER));

		return Result;
	}
	virtual void GetSupportedFormats(TArray<FName>& OutFormats) const override
	{
		OutFormats.Add(NAME_VVM_1_0);
	}

	virtual void ModifyShaderCompilerInput(FShaderCompilerInput& Input) const override
	{
		Input.Environment.SetDefine(TEXT("COMPILER_HLSLCC"), 1);
		Input.Environment.SetDefine(TEXT("COMPILER_VECTORVM"), 1);
		Input.Environment.SetDefine(TEXT("VECTORVM_PROFILE"), 1);
		Input.Environment.SetDefine(TEXT("FORCE_FLOATS"), (uint32)1);

		// minifier has not been tested on vector VM; it's possible this could be removed to improve deduplication rate
		Input.Environment.CompilerFlags.Remove(CFLAG_RemoveDeadCode);

		// source stripping process adds comments which are not handled by this backend
		Input.Environment.CompilerFlags.Add(CFLAG_DisableSourceStripping);
	}

	virtual void CompilePreprocessedShader(const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, FShaderCompilerOutput& Output) const override
	{
		CheckFormat(Input.ShaderFormat);
		CompileVectorVMShader(Input, PreprocessOutput, Output);
	}

	virtual const TCHAR* GetPlatformIncludeDirectory() const
	{
		return TEXT("");
	}
};

/**
 * Module for VectorVM shaders
 */

static IShaderFormat* Singleton = NULL;

class FShaderFormatVectorVMModule : public IShaderFormatModule
{
public:
	virtual ~FShaderFormatVectorVMModule()
	{
#if WITH_EDITORONLY_DATA
		BuildFunctions.Unregister();
#endif
		delete Singleton;
		Singleton = NULL;
	}

	virtual void StartupModule() override
	{
#if WITH_EDITORONLY_DATA
		BuildFunctions.Register(GetShaderFormat(), UE_SHADER_VECTORVM_BUILD_VER);
#endif
	}

	virtual IShaderFormat* GetShaderFormat()
	{
		if (!Singleton)
		{
			Singleton = new FShaderFormatVectorVM();
		}
		return Singleton;
	}

#if WITH_EDITORONLY_DATA
private:
	UE::ShaderBuild::FShaderBuildFunctions BuildFunctions;
#endif
};

IMPLEMENT_MODULE( FShaderFormatVectorVMModule, ShaderFormatVectorVM);
