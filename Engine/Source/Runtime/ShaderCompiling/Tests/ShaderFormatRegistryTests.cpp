// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// These tests load the shader format ShaderCompilingTests is built with, so they exist there only.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "DataDrivenShaderPlatformInfo.h"
#include "Interfaces/IShaderFormat.h"
#include "Misc/ScopeExit.h"
#include "ShaderCore.h"
#include "ShaderFormatRegistry.h"
#include "TestHarness.h"

namespace UE::ShaderCompilingTests
{

static FName GetTestFormat()
{
	return LegacyShaderPlatformToShaderFormat(SP_PCD3D_SM6);
}

} // namespace UE::ShaderCompilingTests

TEST_CASE("Shaders::ShaderFormats::HintedModuleCoversRequiredFormats", "[ShaderCompiling]")
{
	using namespace UE::ShaderCompilingTests;
	ON_SCOPE_EXIT { UE::ShaderFormats::SetHintSource(nullptr); };

	UE::ShaderFormats::SetHintSource([](TArray<FName>& OutModuleHints, TArray<FName>& OutRequiredFormats)
	{
		OutModuleHints.Add("ShaderFormatD3D");
		OutRequiredFormats.Add(GetTestFormat());
	});

	CHECK(UE::ShaderFormats::GetAll().Num() == 1);
	const IShaderFormat* Format = UE::ShaderFormats::Find(GetTestFormat());
	REQUIRE(Format);
	CHECK(UE::ShaderFormats::GetVersion(GetTestFormat()) == Format->GetVersion(GetTestFormat()));
	CHECK(!UE::ShaderFormats::Find("NoSuchShaderFormat"));
}

TEST_CASE("Shaders::ShaderFormats::MissingRequiredFormatLoadsAllModules", "[ShaderCompiling]")
{
	using namespace UE::ShaderCompilingTests;
	ON_SCOPE_EXIT { UE::ShaderFormats::SetHintSource(nullptr); };

	UE::ShaderFormats::SetHintSource([](TArray<FName>& OutModuleHints, TArray<FName>& OutRequiredFormats)
	{
		OutRequiredFormats.Add(GetTestFormat());
	});

	CHECK(UE::ShaderFormats::Find(GetTestFormat()));
}

TEST_CASE("Shaders::ShaderFormats::HintSourceRunsOncePerSet", "[ShaderCompiling]")
{
	using namespace UE::ShaderCompilingTests;
	ON_SCOPE_EXIT { UE::ShaderFormats::SetHintSource(nullptr); };

	int32 Calls = 0;
	UE::ShaderFormats::FHintSource Source = [&Calls](TArray<FName>&, TArray<FName>&) { ++Calls; };

	UE::ShaderFormats::SetHintSource(Source);
	CHECK(Calls == 0);
	UE::ShaderFormats::GetAll();
	UE::ShaderFormats::Find(GetTestFormat());
	CHECK(Calls == 1);

	UE::ShaderFormats::SetHintSource(Source);
	UE::ShaderFormats::GetAll();
	CHECK(Calls == 2);
}

TEST_CASE("Shaders::ShaderFormats::NoHintSourceLoadsAllModules", "[ShaderCompiling]")
{
	using namespace UE::ShaderCompilingTests;

	UE::ShaderFormats::SetHintSource(nullptr);
	CHECK(UE::ShaderFormats::Find(GetTestFormat()));
}

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
