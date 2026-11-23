// Copyright Epic Games, Inc. All Rights Reserved.

#include "Decals/DecalRendering.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Decals/DecalRenderingCommon.h"
#include "LocalVertexFactory.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "MeshMaterialShader.h"
#include "Misc/AutomationTest.h"
#include "RenderUtils.h"
#include "SceneUtils.h"
#include "Shader.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

namespace UE::MeshDecalShaderTests
{
	/** Whether the shader type compiles for the permutation. The decal shader classes are private to their source file, so they are found by name. */
	static bool ShouldCompile(const TCHAR* InShaderTypeName, FMeshMaterialShaderPermutationParameters const& InParameters)
	{
		const FShaderType* ShaderType = FindShaderTypeByName(FHashedName(InShaderTypeName));
		return ShaderType && ShaderType->ShouldCompilePermutation(InParameters);
	}
}

/**
 * Mobile draws projected decals in the mesh decal passes: the projected decal shaders compile for the
 * mobile shader platforms, only for the decal box vertex factory, the legacy per-decal shaders are gone, and the mobile
 * mesh decal passes draw the same stages as the former mobile per-decal pass.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMobileProjectedDecalShadersTest, "System.Renderer.Decals.Mobile.ProjectedDecalShaders", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::EditorContext)
bool FMobileProjectedDecalShadersTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshDecalShaderTests;

	UMaterial* DecalMaterial = UMaterial::GetDefaultMaterial(MD_DeferredDecal);
	const FMaterialResource* DecalResource = DecalMaterial ? DecalMaterial->GetMaterialResource(GMaxRHIShaderPlatform) : nullptr;
	if (!TestNotNull(TEXT("Default decal material resource"), DecalResource))
	{
		return false;
	}
	const FConservativeShaderParameters MaterialParameters(DecalResource);

	const TCHAR* ProjectedDecalVS = TEXT("FProjectedDecalVS");
	const TCHAR* ProjectedDecalPS = TEXT("FProjectedDecalPS");
	const TCHAR* MeshDecalsVS = TEXT("FMeshDecalsVS");
	for (const TCHAR* ShaderTypeName : { ProjectedDecalVS, ProjectedDecalPS, MeshDecalsVS })
	{
		TestNotNull(FString::Printf(TEXT("Shader type %s"), ShaderTypeName), FindShaderTypeByName(FHashedName(ShaderTypeName)));
	}

	const EShaderPlatform MobilePlatforms[] = { SP_VULKAN_ES3_1_ANDROID, SP_OPENGL_ES3_1_ANDROID, SP_METAL_ES3_1_IOS };
	for (const EShaderPlatform Platform : MobilePlatforms)
	{
		if (!FDataDrivenShaderPlatformInfo::IsValid(Platform))
		{
			continue;
		}
		const FString PlatformName = FDataDrivenShaderPlatformInfo::GetName(Platform).ToString();
		const FMeshMaterialShaderPermutationParameters LocalVF(Platform, MaterialParameters, &FLocalVertexFactory::StaticType, 0, EShaderPermutationFlags::None);
		TestTrue(FString::Printf(TEXT("%s: projected decal VS compiles"), *PlatformName), ShouldCompile(ProjectedDecalVS, LocalVF));
		TestTrue(FString::Printf(TEXT("%s: projected decal PS compiles"), *PlatformName), ShouldCompile(ProjectedDecalPS, LocalVF));
		TestEqual(FString::Printf(TEXT("%s: base stage of the default decal material"), *PlatformName),
			int32(DecalRendering::GetBaseRenderStage(DecalRendering::ComputeDecalBlendDesc(Platform, MaterialParameters))),
			int32(IsUsingDBuffers(Platform) ? EDecalRenderStage::BeforeBasePass : (IsMobileDeferredShadingEnabled(Platform) ? EDecalRenderStage::MobileBeforeLighting : EDecalRenderStage::Mobile)));

		const FMeshMaterialShaderPermutationParameters OtherVF(Platform, MaterialParameters, nullptr, 0, EShaderPermutationFlags::None);
		TestFalse(FString::Printf(TEXT("%s: only the decal box vertex factory"), *PlatformName), ShouldCompile(ProjectedDecalVS, OtherVF));

		// A decal material without any mesh usage keeps its projected decal shaders and drops the mesh decal ones for the
		// local vertex factory (unless the platform is configured to ignore the usage), other vertex factories are unaffected.
		FMaterialShaderParameters NoMeshUsageParameters = MaterialParameters;
		NoMeshUsageParameters.bIsUsedWithStaticMesh = 0;
		NoMeshUsageParameters.bIsUsedWithInstancedStaticMeshes = 0;
		NoMeshUsageParameters.bIsUsedWithSkeletalMesh = 0;
		NoMeshUsageParameters.bIsUsedWithInstancedSkinnedMesh = 0;
		NoMeshUsageParameters.bIsUsedWithMeshDeformer = 0;
		const FMeshMaterialShaderPermutationParameters NoMeshUsageLocalVF(Platform, NoMeshUsageParameters, &FLocalVertexFactory::StaticType, 0, EShaderPermutationFlags::None);
		const FMeshMaterialShaderPermutationParameters NoMeshUsageOtherVF(Platform, NoMeshUsageParameters, nullptr, 0, EShaderPermutationFlags::None);
		TestTrue(FString::Printf(TEXT("%s: projected decal VS compiles without mesh usage"), *PlatformName), ShouldCompile(ProjectedDecalVS, NoMeshUsageLocalVF));
		TestEqual(FString::Printf(TEXT("%s: mesh decal VS follows the mesh usage on the local vertex factory"), *PlatformName),
			int32(ShouldCompile(MeshDecalsVS, NoMeshUsageLocalVF)), int32(FLocalVertexFactory::IsSelectedByMaterialUsage(Platform, NoMeshUsageParameters)));
		TestTrue(FString::Printf(TEXT("%s: mesh decal VS compiles on other vertex factories"), *PlatformName), ShouldCompile(MeshDecalsVS, NoMeshUsageOtherVF));

		FMaterialShaderParameters StaticMeshUsageParameters = NoMeshUsageParameters;
		StaticMeshUsageParameters.bIsUsedWithStaticMesh = 1;
		const FMeshMaterialShaderPermutationParameters StaticMeshUsageLocalVF(Platform, StaticMeshUsageParameters, &FLocalVertexFactory::StaticType, 0, EShaderPermutationFlags::None);
		TestTrue(FString::Printf(TEXT("%s: mesh decal VS compiles with static mesh usage"), *PlatformName), ShouldCompile(MeshDecalsVS, StaticMeshUsageLocalVF));
	}

	// The former mobile per-decal shaders are removed.
	for (const TCHAR* LegacyShader : { TEXT("FDeferredDecalVS"), TEXT("FDeferredDecalPS"), TEXT("FDeferredDecalEmissivePS"), TEXT("FDeferredDecalAmbientOcclusionPS"), TEXT("FDeferredDecalMobilePS") })
	{
		TestNull(FString::Printf(TEXT("Legacy shader type %s"), LegacyShader), FindShaderTypeByName(FHashedName(LegacyShader)));
	}

	// Mesh decal pass stages: deferred unchanged, mobile as the former per-decal pass (emissive stage on DBuffer platforms).
	TestEqual(TEXT("Deferred scene color pass"), int32(GetMeshDecalPassRenderStage(ERHIFeatureLevel::SM5, EDecalRenderTargetMode::SceneColor, EShadingPath::Deferred)), int32(EDecalRenderStage::Emissive));
	TestEqual(TEXT("Deferred GBuffer pass"), int32(GetMeshDecalPassRenderStage(ERHIFeatureLevel::SM5, EDecalRenderTargetMode::SceneColorAndGBuffer, EShadingPath::Deferred)), int32(EDecalRenderStage::BeforeLighting));
	TestEqual(TEXT("Mobile GBuffer pass"), int32(GetMeshDecalPassRenderStage(ERHIFeatureLevel::ES3_1, EDecalRenderTargetMode::SceneColorAndGBuffer, EShadingPath::Mobile)), int32(EDecalRenderStage::MobileBeforeLighting));
	TestEqual(TEXT("Mobile DBuffer pass"), int32(GetMeshDecalPassRenderStage(ERHIFeatureLevel::ES3_1, EDecalRenderTargetMode::DBuffer, EShadingPath::Mobile)), int32(EDecalRenderStage::BeforeBasePass));
	const bool bMobileDBuffer = IsUsingDBuffers(GetFeatureLevelShaderPlatform(ERHIFeatureLevel::ES3_1));
	TestEqual(TEXT("Mobile scene color pass"), int32(GetMeshDecalPassRenderStage(ERHIFeatureLevel::ES3_1, EDecalRenderTargetMode::SceneColor, EShadingPath::Mobile)),
		int32(bMobileDBuffer ? EDecalRenderStage::Emissive : EDecalRenderStage::Mobile));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
