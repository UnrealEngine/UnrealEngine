// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// ShaderCompilingTests links neither Engine nor Renderer, so the cvars they own are never registered here.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "GBufferInfo.h"
#include "HAL/IConsoleManager.h"
#include "RHIGlobals.h"
#include "Shader.h"
#include "ShaderCompilerCore.h"
#include "ShaderGenerationUtil.h"
#include "ShaderPlatformCachedIniValue.h"
#include "TestHarness.h"

namespace UE::ShaderCompilingTests
{

TEST_CASE("Shaders::ShaderCompiling::RendererCVars::GBufferFormat", "[Shaders][ShaderCompiling]")
{
	REQUIRE(IConsoleManager::Get().FindConsoleVariable(TEXT("r.GBufferFormat")) == nullptr);
	CHECK(FShaderCompileUtilities::FetchGBufferParamsRuntime(SP_PCD3D_SM6, GBL_Default).LegacyFormatIndex == 1);
#if WITH_EDITOR
	CHECK(FShaderCompileUtilities::FetchGBufferParamsPipeline(SP_PCD3D_SM6, GBL_Default).LegacyFormatIndex == 1);
#endif
}

TEST_CASE("Shaders::ShaderCompiling::RendererCVars::CachedIniValue", "[Shaders][ShaderCompiling]")
{
	const TCHAR* Name = TEXT("r.ShaderCompilingTests.Unregistered");
	CHECK(FShaderPlatformCachedIniValue<int32>(Name).Get(GMaxRHIShaderPlatform) == 0);
	CHECK(FTargetPlatformCachedIniValue<bool>(Name).Get(GMaxRHIShaderPlatform) == false);
	CHECK(IConsoleManager::Get().FindConsoleVariable(Name) == nullptr);
}

#if WITH_EDITOR
TEST_CASE("Shaders::ShaderCompiling::RendererCVars::NoUniformBuffers", "[Shaders][ShaderCompiling]")
{
	const FShaderType* Type = FShaderType::GetShaderTypeByName(TEXT("FValidPS"));
	REQUIRE(Type != nullptr);
	REQUIRE(Type->GetReferencedUniformBuffers().IsEmpty());

	FShaderCompilerEnvironment Environment;
	Type->AddUniformBufferIncludesToEnvironment(Environment, SP_PCD3D_SM6);
	CHECK(!Environment.IncludeVirtualPathToContentsMap.FindRef("/Engine/Generated/GeneratedUniformBuffers.ush").IsEmpty());
}
#endif

} // namespace UE::ShaderCompilingTests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
