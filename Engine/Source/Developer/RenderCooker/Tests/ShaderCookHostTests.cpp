// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The shader cook host a process has when nothing above RenderCooker sets one.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "Cooker/IShaderRecompileRequest.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "GlobalShaderMapCompiling.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/Paths.h"
#include "RenderCooker/IShaderCookHost.h"
#include "RenderCookerTestShaders.h"
#include "RHIStrings.h"
#include "Serialization/MemoryReader.h"
#include "ShaderCompileJobManager.h"
#include "TestHarness.h"

namespace UE::Cook::Tests
{

static FString GetGlobalShaderFile(const FString& OutputDir, FName ShaderFormat)
{
	return OutputDir / "Engine" / FString::Printf(TEXT("GlobalShaderCache-%s.bin"), *ShaderFormat.ToString());
}

TEST_CASE("RenderCooker::ShaderCookHost::DefaultHasNoMaterials", "[RenderCooker]")
{
	IShaderCookHost& Host = GetShaderCookHost();
	CHECK(!Host.RecompileChangedShaders(TEXT("Windows")));
	CHECK(Host.CreateShaderStatsCollector(true) == nullptr);
	CHECK(Host.CreateShaderStatsCollector(false) == nullptr);

	TArray<uint8> Bytes;
	FMemoryReader Ar(Bytes);
	CHECK(!Host.ReadShaderRecompileRequest(TEXT("Windows"), Ar));
}

TEST_CASE("RenderCooker::ShaderCookHost::DefaultCompilesGlobalShaders", "[RenderCooker]")
{
	REQUIRE(GetTestTargetPlatform());
	const TArray<FName> Formats = GetTestShaderFormats();
	REQUIRE(!Formats.IsEmpty());

	const FString OutputDir = MakeTestOutputDirectory();
	GetShaderCookHost().RecompileGlobalShaders(TEXT("Windows"), false, OutputDir);
	CHECK(!GShaderCompileJobManager->IsCompiling());

	for (FName Format : Formats)
	{
		INFO(TCHAR_TO_UTF8(*Format.ToString()));
		const EShaderPlatform Platform = ShaderFormatToLegacyShaderPlatform(Format);
		FGlobalShaderMap* Map = GetGlobalShaderMap(Platform);
		REQUIRE(Map);

		FString FailureReason;
		const bool bComplete = IsGlobalShaderMapComplete(nullptr, Map, Platform, &FailureReason);
		INFO(TCHAR_TO_UTF8(*FailureReason));
		CHECK(bComplete);

		for (int32 Index = 0; Index < GNumTestPermutations; ++Index)
		{
			CHECK(Map->HasShader(&FRenderCookerTestVS::GetStaticType(), Index));
			CHECK(Map->HasShader(&FRenderCookerTestPS::GetStaticType(), Index) == (Index != GSkippedTestPermutation));
		}
		CHECK(IFileManager::Get().FileSize(*GetGlobalShaderFile(OutputDir, Format)) > 0);
	}
	IFileManager::Get().DeleteDirectory(*OutputDir, false, true);
}

// The shaders are compiled once per process, and saved by every call.
TEST_CASE("RenderCooker::ShaderCookHost::DefaultSavesTheSameGlobalShaders", "[RenderCooker]")
{
	const FString OutputDirs[] = { MakeTestOutputDirectory(), MakeTestOutputDirectory() };
	GetShaderCookHost().RecompileGlobalShaders(TEXT("Windows"), false, OutputDirs[0]);
	GetShaderCookHost().RecompileGlobalShaders(TEXT("Windows"), true, OutputDirs[1]);

	for (FName Format : GetTestShaderFormats())
	{
		INFO(TCHAR_TO_UTF8(*Format.ToString()));
		const int64 Size = IFileManager::Get().FileSize(*GetGlobalShaderFile(OutputDirs[0], Format));
		CHECK(Size > 0);
		CHECK(IFileManager::Get().FileSize(*GetGlobalShaderFile(OutputDirs[1], Format)) == Size);
	}
	for (const FString& OutputDir : OutputDirs)
	{
		IFileManager::Get().DeleteDirectory(*OutputDir, false, true);
	}
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
