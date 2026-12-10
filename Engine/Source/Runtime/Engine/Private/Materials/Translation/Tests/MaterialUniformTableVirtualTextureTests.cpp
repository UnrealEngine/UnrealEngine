// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/Translation/Tests/MaterialTranslationTestHarness.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionRuntimeVirtualTextureSample.h"
#include "Materials/MaterialExpressionSparseVolumeTextureSample.h"
#include "Materials/MaterialRenderProxy.h"
#include "Misc/App.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "RHIResources.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "VT/RuntimeVirtualTexture.h"

namespace MaterialUniformTableVirtualTextureTests
{
	using namespace UE::MaterialTranslationTests;

	// Returns the rows of the table holding a vector of the given kind of packed value.
	static TArray<FMaterialUniformValueInfo> GetUniformValues(const FMaterialUniformTable& UniformTable, EMaterialUniformValue Value)
	{
		TArray<FMaterialUniformValueInfo> Rows;
		for (const FMaterialUniformValueInfo& Row : UniformTable.UniformValues)
		{
			if (Row.Value == Value)
			{
				Rows.Add(Row);
			}
		}
		return Rows;
	}

	// Returns whether every packed value of the table is written inside the primitive values.
	static bool AreUniformValuesInBuffer(const FMaterialUniformTable& UniformTable)
	{
		for (const FMaterialUniformValueInfo& Row : UniformTable.UniformValues)
		{
			if (Row.BufferOffset + 4u > UniformTable.NumPrimitiveFloat4s * 4u)
			{
				return false;
			}
		}
		return true;
	}

	// Compiles the shader map of the material and returns whether caching the uniform expressions of its proxy leaves
	// it a uniform buffer of the layout of the shader map.
	static bool CompileAndUpload(FAutomationTestBase& Test, UMaterial& Material)
	{
		Material.PreEditChange(nullptr);
		Material.PostEditChange();

		FMaterialResource* Resource = Material.GetMaterialResource(GMaxRHIShaderPlatform);
		if (!Resource)
		{
			Test.AddError(TEXT("The material has no resource for the running shader platform."));
			return false;
		}
		if (!Resource->IsGameThreadShaderMapComplete())
		{
			Resource->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);
		}
		Resource->FinishCompilation();

		const FMaterialShaderMap* ShaderMap = Resource->GetGameThreadShaderMap();
		if (!ShaderMap || !ShaderMap->GetCompilationOutput().UsesUniformTable())
		{
			Test.AddError(TEXT("The material compiled no shader map with a uniform table."));
			return false;
		}

		const FMaterialRenderProxy* Proxy = Material.GetRenderProxy();
		const FRHIUniformBufferLayout* Layout = ShaderMap->GetUniformBufferLayout();
		TSharedRef<bool> bUploaded = MakeShared<bool>(false);
		ENQUEUE_RENDER_COMMAND(MaterialUniformTableVirtualTextureTestUpload)(
			[Proxy, Layout, bUploaded](FRHICommandListImmediate&)
			{
				FMaterialRenderProxy::UpdateDeferredCachedUniformExpressions();
				const FUniformExpressionCache& Cache = Proxy->UniformExpressionCache[GMaxRHIFeatureLevel];
				*bUploaded = IsValidRef(Cache.UniformBuffer) && Cache.UniformBuffer->GetLayoutPtr() == Layout && Cache.CachedUniformExpressionShaderMap != nullptr;
			});
		FlushRenderingCommands();
		return *bUploaded;
	}
}

// The page table, the physical textures and the packed uniforms of a runtime virtual texture are uniforms of the
// material: the table lists them, the generated HLSL reads them and the render proxy fills them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialUniformTableRuntimeVirtualTextureTest, "System.Engine.Materials.MIR.UniformTableRuntimeVirtualTexture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialUniformTableRuntimeVirtualTextureTest::RunTest(const FString& Parameters)
{
	using namespace MaterialUniformTableVirtualTextureTests;

	if (!UseVirtualTexturing(GMaxRHIShaderPlatform))
	{
		AddInfo(TEXT("Skipped: the running shader platform has no virtual texturing."));
		return true;
	}

	const TStrongObjectPtr<URuntimeVirtualTexture> VirtualTexture(NewObject<URuntimeVirtualTexture>(GetTransientPackage(), NAME_None, RF_Transient));

	const TStrongObjectPtr<UMaterial> Material = NewTestMaterial();
	UMaterialExpressionRuntimeVirtualTextureSample* Sample = AddExpression<UMaterialExpressionRuntimeVirtualTextureSample>(*Material);
	Sample->VirtualTexture = VirtualTexture.Get();
	Sample->MaterialType = VirtualTexture->GetMaterialType();
	Sample->bSinglePhysicalSpace = VirtualTexture->GetSinglePhysicalSpace();
	Material->GetPartial<FMaterialBuildData>().GetExpressionInputForProperty(MP_BaseColor)->Connect(0, Sample);
	Material->GetPartial<FMaterialBuildData>().GetExpressionInputForProperty(MP_Roughness)->Connect(2, Sample);
	Material->UpdateCachedExpressionData();

	FTranslation Translation;
	UTEST_TRUE(TEXT("The material translates"), Translation.TranslateOrError(*this, *Material));
	UTEST_TRUE(TEXT("The uniforms are in a uniform table"), Translation.CompilationOutput.UsesUniformTable());

	const FMaterialUniformTable& UniformTable = Translation.CompilationOutput.UniformTable;
	const TConstArrayView<FMaterialTextureParameterInfo> VirtualTextures = UniformTable.TextureParameters[(uint32)EMaterialTextureParameterType::Virtual];
	UTEST_TRUE(TEXT("The layers read are virtual textures of the table"), VirtualTextures.Num() > 0);
	for (const FMaterialTextureParameterInfo& Texture : VirtualTextures)
	{
		UTEST_TRUE(TEXT("A virtual texture knows its layer of the runtime virtual texture"), Texture.VirtualTextureLayerIndex < VirtualTextures.Num());
	}

	// The pixel and the compute stage look the page table up differently, each through its own stack.
	const int32 NumStacks = UniformTable.VTStacks.Num();
	UTEST_TRUE(TEXT("The layers are read through the stacks of the table"), NumStacks > 0);
	for (const FMaterialVirtualTextureStack& Stack : UniformTable.VTStacks)
	{
		UTEST_TRUE(TEXT("A stack is the one of the runtime virtual texture"), Stack.IsPreallocatedStack());
		UTEST_TRUE(TEXT("A stack has layers"), Stack.GetNumLayers() > 0u);
	}
	for (int32 TextureIndex = 0; TextureIndex < VirtualTextures.Num(); ++TextureIndex)
	{
		const bool bIsLayer = UniformTable.VTStacks.ContainsByPredicate([TextureIndex](const FMaterialVirtualTextureStack& Stack) { return Stack.FindLayer(TextureIndex) != INDEX_NONE; });
		UTEST_TRUE(TEXT("Each virtual texture is a layer of a stack"), bIsLayer);
	}

	const TArray<FMaterialUniformValueInfo> PageTableUniforms = GetUniformValues(UniformTable, EMaterialUniformValue::VirtualTexturePageTable);
	UTEST_EQUAL(TEXT("The page table of each stack has its two packed uniforms"), PageTableUniforms.Num(), 2 * NumStacks);
	for (int32 StackIndex = 0; StackIndex < NumStacks; ++StackIndex)
	{
		int32 ElementMask = 0;
		for (const FMaterialUniformValueInfo& PageTableUniform : PageTableUniforms)
		{
			ElementMask |= PageTableUniform.SourceIndex == StackIndex ? 1 << PageTableUniform.Element : 0;
		}
		UTEST_EQUAL(TEXT("The packed uniforms of a page table are the two vectors of its stack"), ElementMask, 3);
	}
	UTEST_EQUAL(TEXT("Each virtual texture has its packed uniform"), GetUniformValues(UniformTable, EMaterialUniformValue::VirtualTexture).Num(), VirtualTextures.Num());
	UTEST_TRUE(TEXT("The packed uniforms are inside the primitive values"), AreUniformValuesInBuffer(UniformTable));

	// The sample has no coordinates: it reads the world to UV transform of the runtime virtual texture.
	const bool bReadsTransform = UniformTable.TextureValues.ContainsByPredicate([](const FMaterialTextureValueInfo& TextureValue)
	{
		return TextureValue.Value == EMaterialTextureValue::RuntimeVirtualTextureUniform;
	});
	UTEST_TRUE(TEXT("The transform of the runtime virtual texture is read from the table"), bReadsTransform);

	const FString HLSL = Translation.TranslateToHLSL();
	UTEST_TRUE(TEXT("The page table is read from the uniform buffer"), HLSL.Contains(TEXT(".VirtualTexturePageTable0_0")));
	UTEST_TRUE(TEXT("The physical texture is read from the uniform buffer"), HLSL.Contains(TEXT(".VirtualTexturePhysical_0")));
	UTEST_FALSE(TEXT("The packed uniforms of the page table are not in a section of their own"), HLSL.Contains(TEXT("VTPackedPageTableUniform")) || HLSL.Contains(TEXT("VIRTUALTEXTURE_PAGETABLE_")));
	UTEST_FALSE(TEXT("The packed uniforms of the textures are not in a section of their own"), HLSL.Contains(TEXT("VTPackedUniform")));

	if (FApp::CanEverRender())
	{
		UTEST_TRUE(TEXT("The proxy of the material has a uniform buffer of the layout of the table"), CompileAndUpload(*this, *Material));
	}

	return true;
}

// The textures and the packed uniforms of a sparse volume texture are uniforms of the material.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialUniformTableSparseVolumeTextureTest, "System.Engine.Materials.MIR.UniformTableSparseVolumeTexture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialUniformTableSparseVolumeTextureTest::RunTest(const FString& Parameters)
{
	using namespace MaterialUniformTableVirtualTextureTests;

	const TStrongObjectPtr<UStaticSparseVolumeTexture> SparseVolumeTexture(NewObject<UStaticSparseVolumeTexture>(GetTransientPackage(), NAME_None, RF_Transient));

	const TStrongObjectPtr<UMaterial> Material = NewTestMaterial();
	UMaterialExpressionSparseVolumeTextureSample* Sample = AddExpression<UMaterialExpressionSparseVolumeTextureSample>(*Material);
	Sample->SparseVolumeTexture = SparseVolumeTexture.Get();
	Material->GetPartial<FMaterialBuildData>().GetExpressionInputForProperty(MP_EmissiveColor)->Connect(0, Sample);
	Material->UpdateCachedExpressionData();

	FTranslation Translation;
	UTEST_TRUE(TEXT("The material translates"), Translation.TranslateOrError(*this, *Material));
	UTEST_TRUE(TEXT("The uniforms are in a uniform table"), Translation.CompilationOutput.UsesUniformTable());

	const FMaterialUniformTable& UniformTable = Translation.CompilationOutput.UniformTable;
	UTEST_EQUAL(TEXT("The table has the sparse volume texture"), UniformTable.TextureParameters[(uint32)EMaterialTextureParameterType::SparseVolume].Num(), 1);

	const TArray<FMaterialUniformValueInfo> PackedUniforms = GetUniformValues(UniformTable, EMaterialUniformValue::SparseVolumeTexture);
	UTEST_EQUAL(TEXT("The sparse volume texture has its two packed uniforms"), PackedUniforms.Num(), 2);
	UTEST_TRUE(TEXT("The packed uniforms are the two vectors of the texture"),
		PackedUniforms[0].SourceIndex == 0 && PackedUniforms[1].SourceIndex == 0 && PackedUniforms[0].Element + PackedUniforms[1].Element == 1);
	UTEST_TRUE(TEXT("The packed uniforms are inside the primitive values"), AreUniformValuesInBuffer(UniformTable));

	const FString HLSL = Translation.TranslateToHLSL();
	UTEST_TRUE(TEXT("The page table is read from the uniform buffer"), HLSL.Contains(TEXT(".SparseVolumeTexturePageTable_0")));
	UTEST_FALSE(TEXT("The packed uniforms are not in a section of their own"), HLSL.Contains(TEXT("SVTPackedUniform")));

	if (FApp::CanEverRender())
	{
		UTEST_TRUE(TEXT("The proxy of the material has a uniform buffer of the layout of the table"), CompileAndUpload(*this, *Material));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
