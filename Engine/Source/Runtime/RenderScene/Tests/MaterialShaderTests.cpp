// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "MaterialShader.h"
#include "RenderSceneInterface.h"
#include "ViewUniformShaderParameters.h"

#include "TestHarness.h"

// The deprecated FSceneView overloads take any type with the view's members, so these stand-ins check them without Engine.
namespace UE::RenderScene::Private::MaterialShaderTests
{
	struct FTestViewFamily
	{
		const FRenderSceneInterface* Scene = nullptr;
	};

	struct FTestView
	{
		const FTestViewFamily* Family = nullptr;
		bool bShouldBindInstancedViewUB = false;

		FViewShaderParameters GetShaderParameters() const
		{
			return FViewShaderParameters();
		}

		TUniformBufferRef<FInstancedViewUniformShaderParameters> GetInstancedViewUniformBuffer() const
		{
			return TUniformBufferRef<FInstancedViewUniformShaderParameters>();
		}
	};

	struct FNotAView
	{
	};

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	template<typename TView>
	constexpr bool CanSetParametersWithView = requires(FMaterialShader& Shader, FRHIBatchedShaderParameters& BatchedParameters, const FMaterial& Material, const TView& View)
	{
		Shader.SetParameters(BatchedParameters, nullptr, Material, View);
	};

	template<typename TView>
	constexpr bool CanSetViewParametersWithView = requires(FMaterialShader& Shader, FRHIBatchedShaderParameters& BatchedParameters, const TView& View, const TUniformBufferRef<FViewUniformShaderParameters>& ViewUniformBuffer)
	{
		Shader.SetViewParameters(BatchedParameters, View, ViewUniformBuffer);
	};
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	static_assert(CanSetParametersWithView<FTestView>);
	static_assert(!CanSetParametersWithView<FNotAView>);
	static_assert(CanSetViewParametersWithView<FTestView>);
	static_assert(!CanSetViewParametersWithView<FNotAView>);
}

TEST_CASE("RenderScene::MaterialShader::DeprecatedViewOverloads", "[RenderScene][Smoke]")
{
	using namespace UE::RenderScene::Private::MaterialShaderTests;

	// Taking the addresses instantiates the forwarders' bodies, so they compile against a view's members.
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	void (FMaterialShader::*SetParametersWithView)(FRHIBatchedShaderParameters&, const FMaterialRenderProxy*, const FMaterial&, const FTestView&) = &FMaterialShader::SetParameters;
	void (FMaterialShader::*SetViewParametersWithView)(FRHIBatchedShaderParameters&, const FTestView&, const TUniformBufferRef<FViewUniformShaderParameters>&) = &FMaterialShader::SetViewParameters;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	CHECK(SetParametersWithView != nullptr);
	CHECK(SetViewParametersWithView != nullptr);
}

#endif // WITH_LOW_LEVEL_TESTS
