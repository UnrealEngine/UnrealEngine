// Copyright Epic Games, Inc. All Rights Reserved.

#include "VulkanCommon.h"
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

extern void ModifyVulkanCompilerInput(FShaderCompilerInput& Input);

extern void CompileVulkanShader(
	const FShaderCompilerInput& Input,
	const FShaderPreprocessOutput& InPreprocessOutput,
	FShaderCompilerOutput& Output);

static constexpr FGuid UE_SHADER_VULKAN_ES3_1_VER("00CA23E5-FD5D-489C-BD16-8C1BCCC2F740");
static constexpr FGuid UE_SHADER_VULKAN_SM5_VER("11B201DB-96EC-45F1-A149-5B9F8694F381");
static constexpr FGuid UE_SHADER_VULKAN_SM6_VER("506C4300-261F-4B9B-97AE-3921B3CFFF34");

/** Version for any code in this module that affects build function input/output in a way that is not covered by GetVersion. */
static constexpr FGuid UE_SHADER_VULKAN_BUILD_VER("5EE7B519-C906-42D8-8954-9C52F5F26CD9");

class FShaderFormatVulkan : public UE::ShaderCompilerCommon::FBaseShaderFormat
{
	FGuid InternalGetVersion(FName Format) const
	{
		if (Format == NAME_VULKAN_SM6 || Format == NAME_VULKAN_SM6_LINUX || Format == NAME_VULKAN_SM6_ANDROID)
		{
			return UE_SHADER_VULKAN_SM6_VER;
		}

		if (Format == NAME_VULKAN_SM5 || Format == NAME_VULKAN_SM5_LINUX || Format == NAME_VULKAN_SM5_ANDROID)
		{
			return UE_SHADER_VULKAN_SM5_VER;
		}

		if (Format == NAME_VULKAN_ES3_1_ANDROID || Format == NAME_VULKAN_ES3_1_LINUX || Format == NAME_VULKAN_ES3_1)
		{
			return UE_SHADER_VULKAN_ES3_1_VER;
		}

		FString FormatStr = Format.ToString();
		checkf(0, TEXT("Invalid shader format passed to Vulkan shader compiler: %s"), *FormatStr);
		return FGuid();
	}

	uint32 ShaderConductorVersionHash;

public:

	FShaderFormatVulkan(uint32 InShaderConductorVersionHash)
		: ShaderConductorVersionHash(InShaderConductorVersionHash)
	{
	}

	virtual uint32 GetVersion(FName Format) const override
	{
		uint32 Version = GetTypeHash(InternalGetVersion(Format));
		Version = HashCombine(Version, GetTypeHash(ShaderConductorVersionHash));

	#if VULKAN_ENABLE_BINDING_DEBUG_NAMES
		Version = HashCombine(Version, 0xFC0848E2);
	#endif

		return Version;
	}
	virtual void GetSupportedFormats(TArray<FName>& OutFormats) const
	{
		OutFormats.Add(NAME_VULKAN_ES3_1_ANDROID);
		OutFormats.Add(NAME_VULKAN_SM5_ANDROID);
		OutFormats.Add(NAME_VULKAN_SM6_ANDROID);

		OutFormats.Add(NAME_VULKAN_ES3_1);
		OutFormats.Add(NAME_VULKAN_SM5);
		OutFormats.Add(NAME_VULKAN_SM6);

		OutFormats.Add(NAME_VULKAN_ES3_1_LINUX);
		OutFormats.Add(NAME_VULKAN_SM5_LINUX);
		OutFormats.Add(NAME_VULKAN_SM6_LINUX);
	}

	virtual void ModifyShaderCompilerInput(FShaderCompilerInput& Input) const override
	{
		ModifyVulkanCompilerInput(Input);
	}

	virtual void CompilePreprocessedShader(const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, FShaderCompilerOutput& Output) const override
	{
		CompileVulkanShader(Input, PreprocessOutput, Output);
	}

	virtual const TCHAR* GetPlatformIncludeDirectory() const
	{
		return TEXT("Vulkan");
	}
};

/**
 * Module for Vulkan shaders
 */

static IShaderFormat* Singleton = nullptr;

class FVulkanShaderFormatModule : public IShaderFormatModule, public FShaderConductorModuleWrapper
{
public:
	virtual ~FVulkanShaderFormatModule()
	{
#if WITH_EDITORONLY_DATA
		BuildFunctions.Unregister();
#endif
		delete Singleton;
		Singleton = nullptr;
	}

	virtual void StartupModule() override
	{
#if WITH_EDITORONLY_DATA
		BuildFunctions.Register(GetShaderFormat(), UE_SHADER_VULKAN_BUILD_VER);
#endif
	}

	virtual IShaderFormat* GetShaderFormat()
	{
		if (!Singleton)
		{
			Singleton = new FShaderFormatVulkan(FShaderConductorModuleWrapper::GetModuleVersionHash());
		}

		return Singleton;
	}

	virtual void ShutdownModule() override
	{
		CrossCompiler::FShaderConductorContext::Shutdown();
	}

#if WITH_EDITORONLY_DATA
private:
	UE::ShaderBuild::FShaderBuildFunctions BuildFunctions;
#endif
};

IMPLEMENT_MODULE( FVulkanShaderFormatModule, VulkanShaderFormat);
