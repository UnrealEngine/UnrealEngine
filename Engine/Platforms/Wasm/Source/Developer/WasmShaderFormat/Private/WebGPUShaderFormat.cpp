// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebGPUShaderFormat.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/IShaderFormatModule.h"
#include "ShaderBuildFunction.h"
#include "ShaderCore.h"
#include "ShaderCompilerCommon.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterParser.h"
#include "ShaderPreprocessor.h"
#include "ShaderPreprocessTypes.h"
#include "DXCWrapper.h"
#include "ShaderConductorContext.h"
#include "RHIShaderFormatDefinitions.inl"

extern void ModifyWebGPUCompilerInput(FShaderCompilerInput& Input);

extern void CompileWebGPUShader(
	const FShaderCompilerInput& Input,
	const FShaderPreprocessOutput& InPreprocessOutput,
	FShaderCompilerOutput& Output);

static constexpr FGuid UE_SHADER_WEBGPU_MOBILE_VER("936CD407-8B17-4199-9B66-85ED18F4A0A1");

static FName NAME_WEBGPU_MOBILE("SF_WEBGPU_MOBILE");

/** Version for any code in this module that affects build function input/output in a way that is not covered by GetVersion. */
static constexpr FGuid UE_SHADER_WEBGPU_BUILD_VER("D8A66976-58BB-4C0A-A057-37B0657F045B");

class FWebGPUShaderFormat : public UE::ShaderCompilerCommon::FBaseShaderFormat
{
	FGuid InternalGetVersion(FName Format) const
	{
		if (Format == NAME_WEBGPU_MOBILE)
		{
			return UE_SHADER_WEBGPU_MOBILE_VER;
		}

		FString FormatStr = Format.ToString();
		checkf(0, TEXT("Invalid shader format passed to Vulkan shader compiler: %s"), *FormatStr);
		return FGuid();
	}

	uint32 ShaderConductorVersionHash;

public:

	FWebGPUShaderFormat(uint32 InShaderConductorVersionHash)
		: ShaderConductorVersionHash(InShaderConductorVersionHash)
	{
	}

	virtual uint32 GetVersion(FName Format) const override
	{
		uint32 Version = GetTypeHash(InternalGetVersion(Format));
		Version = HashCombine(Version, GetTypeHash(ShaderConductorVersionHash));

	//#if VULKAN_ENABLE_BINDING_DEBUG_NAMES
	//	Version = HashCombine(Version, 0xFC0848E2);
	//#endif

		return Version;
	}
	virtual void GetSupportedFormats(TArray<FName>& OutFormats) const override
	{
		OutFormats.Add(NAME_WEBGPU_MOBILE);
	}

	virtual void ModifyShaderCompilerInput(FShaderCompilerInput& Input) const override
	{
		ModifyWebGPUCompilerInput(Input);
	}

	virtual void CompilePreprocessedShader(const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, FShaderCompilerOutput& Output) const override
	{
		CompileWebGPUShader(Input, PreprocessOutput, Output);
	}

	virtual const TCHAR* GetPlatformIncludeDirectory() const override
	{
		return TEXT("Wasm");
	}
};

/**
 * Module for Vulkan shaders
 */

static IShaderFormat* Singleton = nullptr;

class FWebGPUShaderFormatModule : public IShaderFormatModule, public FShaderConductorModuleWrapper
{
public:
	virtual ~FWebGPUShaderFormatModule()
	{
#if WITH_EDITORONLY_DATA
		BuildFunctions.Unregister();
#endif
		delete Singleton;
		Singleton = nullptr;
	}

	virtual IShaderFormat* GetShaderFormat() override
	{
		if (!Singleton)
		{
			Singleton = new FWebGPUShaderFormat(FShaderConductorModuleWrapper::GetModuleVersionHash());
		}

		return Singleton;
	}

	virtual void StartupModule() override
	{
		FString MainRealShaderDirectory = FPaths::EnginePlatformExtensionDir(TEXT("Wasm")) / TEXT("Shaders");
		if (FPaths::DirectoryExists(MainRealShaderDirectory))
		{
			AddShaderSourceDirectoryMapping(TEXT("/Platform/Wasm"), MainRealShaderDirectory);
		}

#if WITH_EDITORONLY_DATA
		BuildFunctions.Register(GetShaderFormat(), UE_SHADER_WEBGPU_BUILD_VER);
#endif
	}

	virtual void ShutdownModule() override
	{
#if WITH_EDITORONLY_DATA
		BuildFunctions.Unregister();
#endif
		CrossCompiler::FShaderConductorContext::Shutdown();
	}

#if WITH_EDITORONLY_DATA
private:
	UE::ShaderBuild::FShaderBuildFunctions BuildFunctions;
#endif
};

IMPLEMENT_MODULE( FWebGPUShaderFormatModule, WebGPUShaderFormat);
