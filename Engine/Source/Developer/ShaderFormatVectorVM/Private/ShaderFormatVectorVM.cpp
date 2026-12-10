// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//

#include "ShaderFormatVectorVM.h"
#include "CoreMinimal.h"
#include "DXCWrapper.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/IShaderFormatModule.h"
#include "ShaderBuildFunction.h"
#include "hlslcc.h"
#include "ShaderCompilerCommon.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "VectorVMDXCCompiler.h"



extern bool CompileVectorVMShader(
	const FShaderCompilerInput& Input,
	const FShaderPreprocessOutput& PreprocessOutput,
	FShaderCompilerOutput& Output);

static FName NAME_VVM_1_0(TEXT("VVM_1_0"));
static FName NAME_VVM_DXC(TEXT("VVM_DXC"));

// Bumped when the HLSLcc-based (VVM_1_0) compilation pipeline changes.
static constexpr FGuid UE_SHADER_VECTORVM_VER("E89CAF42-84E6-4F21-9813-EF9505438748");

// Bumped when the DXC/SPIR-V-based (VVM_DXC) compilation pipeline changes.
static constexpr FGuid UE_SHADER_VECTORVM_DXC_VER("EB5ABECF-823D-4D21-9541-CDDBDD001F60");

/** Version for any code in this module that affects build function input/output in a way that is not covered by GetVersion. */
static constexpr FGuid UE_SHADER_VECTORVM_BUILD_VER("87D28E8B-C348-45EA-A97B-533BF8F5A504");

class FShaderFormatVectorVM : public UE::ShaderCompilerCommon::FBaseShaderFormat
{
	enum class VectorVMFormats : uint8
	{
		VVM_1_0,
		VVM_DXC,
	};

	void CheckFormat(FName Format) const
	{
		check(Format == NAME_VVM_1_0 || Format == NAME_VVM_DXC);
	}

	/** Folded into the VVM_DXC version so a ShaderConductor/DXC upgrade invalidates cached bytecode. */
	uint32 ShaderConductorVersionHash = 0;

public:
	explicit FShaderFormatVectorVM(uint32 InShaderConductorVersionHash)
		: ShaderConductorVersionHash(InShaderConductorVersionHash)
	{
	}

	virtual uint32 GetVersion(FName Format) const override
	{
		CheckFormat(Format);

		if (Format == NAME_VVM_1_0)
		{
			const uint32 VVMVersion = (uint32)VectorVMFormats::VVM_1_0;
			uint32 Result = GetTypeHash(HLSLCC_VersionMinor);
			Result = HashCombine(Result, GetTypeHash(VVMVersion));
			Result = HashCombine(Result, GetTypeHash(UE_SHADER_VECTORVM_VER));
			return Result;
		}
		else // VVM_DXC
		{
			const uint32 VVMVersion = (uint32)VectorVMFormats::VVM_DXC;
			uint32 Result = GetTypeHash(VVMVersion);
			Result = HashCombine(Result, GetTypeHash(UE_SHADER_VECTORVM_DXC_VER));
			Result = HashCombine(Result, ShaderConductorVersionHash);
			return Result;
		}
	}

	virtual void GetSupportedFormats(TArray<FName>& OutFormats) const override
	{
		OutFormats.Add(NAME_VVM_1_0);
		OutFormats.Add(NAME_VVM_DXC);
	}

	virtual void ModifyShaderCompilerInput(FShaderCompilerInput& Input) const override
	{
		// The backend is chosen only by the requested format: it is part of the job key and DDC key, and a
		// ShaderCompileWorker would not see an editor-side override.
		const bool bUseHLSLcc = (Input.ShaderFormat == NAME_VVM_1_0);

		if (bUseHLSLcc)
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
		else // VVM_DXC
		{
			Input.Environment.SetDefine(TEXT("COMPILER_DXC"), 1);
			Input.Environment.SetDefine(TEXT("COMPILER_VECTORVM"), 1);
			Input.Environment.SetDefine(TEXT("VECTORVM_PROFILE"), 1);
			Input.Environment.SetDefine(TEXT("FORCE_FLOATS"), (uint32)1);

			// vec2/vec3/vec4 (GLSL-style names that HLSLcc accepts) are typedefs in VectorVM.ush, not macros here: a
			// macro would also rewrite identifiers named vec3.

			Input.Environment.CompilerFlags.Remove(CFLAG_RemoveDeadCode);
			Input.Environment.CompilerFlags.Add(CFLAG_DisableSourceStripping);
		}
	}

	virtual void CompilePreprocessedShader(const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, FShaderCompilerOutput& Output) const override
	{
		CheckFormat(Input.ShaderFormat);

		// The backend is chosen only by the requested format: it is part of the job key and DDC key, and a
		// ShaderCompileWorker would not see an editor-side override.
		const bool bUseHLSLcc = (Input.ShaderFormat == NAME_VVM_1_0);

		if (bUseHLSLcc)
		{
			CompileVectorVMShader(Input, PreprocessOutput, Output);
		}
		else // VVM_DXC
		{
			CompileVectorVMShaderDXC(Input, PreprocessOutput, Output);
		}
	}

	virtual const TCHAR* GetPlatformIncludeDirectory() const override
	{
		return TEXT("");
	}
};

/**
 * Module for VectorVM shaders
 */

static IShaderFormat* Singleton = NULL;

// FShaderConductorModuleWrapper loads ShaderConductor.dll from Binaries/ThirdParty before the VVM_DXC path makes its
// first delay-loaded call; without it VVM_DXC only works if another format already loaded the DLL.
class FShaderFormatVectorVMModule : public IShaderFormatModule, public FShaderConductorModuleWrapper
{
public:
	virtual ~FShaderFormatVectorVMModule()
	{
		BuildFunctions.Unregister();
		delete Singleton;
		Singleton = NULL;
	}

	virtual void StartupModule() override
	{
		BuildFunctions.Register(GetShaderFormat(), UE_SHADER_VECTORVM_BUILD_VER);
	}

	virtual IShaderFormat* GetShaderFormat() override
	{
		if (!Singleton)
		{
			Singleton = new FShaderFormatVectorVM(FShaderConductorModuleWrapper::GetModuleVersionHash());
		}
		return Singleton;
	}

private:
	UE::ShaderBuild::FShaderBuildFunctions BuildFunctions;
};

IMPLEMENT_MODULE( FShaderFormatVectorVMModule, ShaderFormatVectorVM);
