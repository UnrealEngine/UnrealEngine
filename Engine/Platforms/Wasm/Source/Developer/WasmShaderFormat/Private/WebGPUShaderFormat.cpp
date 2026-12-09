// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/IShaderFormatModule.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderBuildFunction.h"
#include "ShaderCompilerCommon.h"
#include "ShaderConductorContext.h"
#include "DXCWrapper.h"
#include "ShaderCore.h"
#include "WebGPUShaderCompiler.h"
#include "WebGPUTint.h"

static const FName NAME_SF_WEBGPU_MOBILE(TEXT("SF_WEBGPU_MOBILE"));

// Change to recompile every SF_WEBGPU_MOBILE shader
static constexpr FGuid UE_SHADER_WEBGPU_MOBILE_VER(0x393B95CB, 0x7FEC4ACD, 0xB238BBD8, 0x5E61A0F3);

// Change for any code in this module that affects build function input or output in a way GetVersion does not cover
static constexpr FGuid UE_SHADER_WEBGPU_BUILD_VER(0x848FA7A6, 0x578F4A26, 0xBDD82F8E, 0x06237B6C);

class FWebGPUShaderFormat : public UE::ShaderCompilerCommon::FBaseShaderFormat
{
public:
	explicit FWebGPUShaderFormat(uint32 InShaderConductorVersionHash)
		: ShaderConductorVersionHash(InShaderConductorVersionHash)
	{
	}

	virtual uint32 GetVersion(FName Format) const override
	{
		checkf(Format == NAME_SF_WEBGPU_MOBILE, TEXT("Invalid shader format passed to the WebGPU shader compiler: %s"), *Format.ToString());
		uint32 Version = GetTypeHash(UE_SHADER_WEBGPU_MOBILE_VER);
		Version = HashCombine(Version, ShaderConductorVersionHash);
		Version = HashCombine(Version, UE::WebGPUShaderFormat::GetTintVersionHash());
		return Version;
	}

	virtual void GetSupportedFormats(TArray<FName>& OutFormats) const override
	{
		OutFormats.Add(NAME_SF_WEBGPU_MOBILE);
	}

	virtual bool CanCompileBinaryShaders() const override
	{
		return WITH_UE_TINT != 0;
	}

	virtual void ModifyShaderCompilerInput(FShaderCompilerInput& Input) const override
	{
		UE::WebGPUShaderFormat::ModifyCompilerInput(Input);
	}

	virtual void CompilePreprocessedShader(const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, FShaderCompilerOutput& Output) const override
	{
		UE::WebGPUShaderFormat::CompileShader(Input, PreprocessOutput, Output);
	}

	virtual const TCHAR* GetPlatformIncludeDirectory() const override
	{
		return TEXT("Wasm");
	}

private:
	uint32 ShaderConductorVersionHash;
};

class FWebGPUShaderFormatModule : public IShaderFormatModule, public FShaderConductorModuleWrapper
{
public:
	virtual ~FWebGPUShaderFormatModule()
	{
#if WITH_EDITORONLY_DATA
		BuildFunctions.Unregister();
#endif
	}

	virtual IShaderFormat* GetShaderFormat() override
	{
		if (!ShaderFormat)
		{
			ShaderFormat = MakeUnique<FWebGPUShaderFormat>(FShaderConductorModuleWrapper::GetModuleVersionHash());
		}
		return ShaderFormat.Get();
	}

	virtual void StartupModule() override
	{
		const FString ShaderDirectory = FPaths::Combine(FPaths::EnginePlatformExtensionDir(TEXT("Wasm")), TEXT("Shaders"));
		if (FPaths::DirectoryExists(ShaderDirectory))
		{
			AddShaderSourceDirectoryMapping(TEXT("/Platform/Wasm"), ShaderDirectory);
		}
#if WITH_EDITORONLY_DATA
		BuildFunctions.Register(GetShaderFormat(), UE_SHADER_WEBGPU_BUILD_VER);
#endif
		if (FPlatformMisc::GetEnvironmentVariable(TEXT("WEBGPU_SHADERFORMAT_SELFTEST")) == TEXT("1"))
		{
			UE::WebGPUShaderFormat::RunSelfTest();
		}
	}

	virtual void ShutdownModule() override
	{
#if WITH_EDITORONLY_DATA
		BuildFunctions.Unregister();
#endif
		CrossCompiler::FShaderConductorContext::Shutdown();
	}

private:
	TUniquePtr<FWebGPUShaderFormat> ShaderFormat;
#if WITH_EDITORONLY_DATA
	UE::ShaderBuild::FShaderBuildFunctions BuildFunctions;
#endif
};

IMPLEMENT_MODULE(FWebGPUShaderFormatModule, WebGPUShaderFormat);
