// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "GlobalShader.h"
#include "HAL/FileManager.h"
#include "Misc/CString.h"
#include "Misc/Paths.h"
#include "ScreenPixelShader.h"
#include "Shader.h"
#include "ShaderParameterMacros.h"
#include "TestHarness.h"

// RHIs draw with FScreenPS, so it has to exist in targets without Engine. This executable links RenderCore without Engine.
TEST_CASE("RenderCore::ScreenPixelShader::IsRegisteredWithoutEngine", "[RenderCore][ScreenPixelShader]")
{
	FShaderParametersMetadataRegistration::CommitAll();
	FShaderTypeRegistration::CommitAll();

	const FShaderType* const ShaderType = FShaderType::GetShaderTypeByName(TEXT("FScreenPS"));
	REQUIRE(ShaderType != nullptr);
	CHECK(ShaderType == &FScreenPS::GetStaticType());
	REQUIRE(ShaderType->GetGlobalShaderType() != nullptr);
	CHECK(ShaderType->GetFrequency() == SF_Pixel);

	// The cook compiles global shaders from this file and entry point
	CHECK(FCString::Strcmp(ShaderType->GetFunctionName(), TEXT("Main")) == 0);
	FString SourceFile = ShaderType->GetShaderFilename();
	REQUIRE(SourceFile.RemoveFromStart(TEXT("/Engine/")));
	CHECK(IFileManager::Get().FileExists(*FPaths::Combine(FPaths::EngineDir(), TEXT("Shaders"), SourceFile)));
}

#endif // WITH_LOW_LEVEL_TESTS
