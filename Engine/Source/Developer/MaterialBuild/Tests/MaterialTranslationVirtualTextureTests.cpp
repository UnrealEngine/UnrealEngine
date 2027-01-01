// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The translation of virtual textures (streamed, runtime, mesh paint and collections), sparse volume textures and material
// cache fields without Engine, as a cooker without it runs it.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "MaterialParameterExpressionTestTypes.h"
#include "MaterialTranslationTestHelpers.h"
#include "Materials/MaterialExpressionMeshPaintTextureObject.h"
#include "Materials/MaterialExpressionRuntimeVirtualTextureSample.h"
#include "Materials/MaterialExpressionSparseVolumeTextureSample.h"
#include "Materials/MaterialExpressionTextureObjectFromCollection.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/Translation/MaterialTextureKindTranslation.h"
#include "RHIShaderPlatform.h"
#include "RenderUtils.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "TestHarness.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "VT/RuntimeVirtualTexture.h"

namespace UE::MaterialBuild::Tests::Translation
{

namespace
{
	// Turns virtual texturing on or off for the shader platform the tests translate for, and puts the setting back after.
	struct FVirtualTexturingScope
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VirtualTextures"));
		int32 SavedValue = 0;
		EConsoleVariableFlags SavedSetBy = ECVF_SetByConstructor;

		explicit FVirtualTexturingScope(bool bEnabled)
		{
			REQUIRE(Variable);
			SavedValue = Variable->GetInt();
			SavedSetBy = EConsoleVariableFlags(Variable->GetFlags() & ECVF_SetByMask);
			// A value set above code priority, e.g. from the command line, only yields to a value set at its own priority.
			Variable->Set(bEnabled ? 1 : 0, EConsoleVariableFlags(FMath::Max<uint32>(SavedSetBy, ECVF_SetByCode)));
		}

		~FVirtualTexturingScope()
		{
			if (SavedSetBy < ECVF_SetByCode)
			{
				Variable->Unset(ECVF_SetByCode);
			}
			if (Variable->GetInt() != SavedValue || EConsoleVariableFlags(Variable->GetFlags() & ECVF_SetByMask) != SavedSetBy)
			{
				Variable->ClearFlags(ECVF_SetByMask);
				Variable->Set(SavedValue, SavedSetBy);
			}
		}

		UE_NONCOPYABLE(FVirtualTexturingScope);
	};

	// A sample of a new virtual texture, connected to an input of the material.
	void AddVirtualSample(UMaterial& Material, FExpressionInput& Input)
	{
		UTexture2D* Texture = NewObject<UTexture2D>(&Material);
		Texture->SRGB = true;
		Texture->VirtualTextureStreaming = true;
		UMaterialExpressionTextureSample* Sample = AddExpression<UMaterialExpressionTextureSample>(Material);
		Sample->Texture = Texture;
		Sample->SamplerType = SAMPLERTYPE_VirtualColor;
		Input.Connect(0, Sample);
	}
}

// Catches a virtual texture sample that no longer translates without Engine, or that loses its stack, which the renderer
// binds the page table by.
TEST_CASE("MaterialBuild::VirtualTexture::A virtual texture sample reads its page table", "[MaterialBuild][VirtualTexture]")
{
	const FVirtualTexturingScope VirtualTexturing(true);
	REQUIRE(UseVirtualTexturing(SP_PCD3D_SM6));
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	AddVirtualSample(*Material, Material->GetEditorOnlyData()->BaseColor);

	const FTranslation Translation = Translate(*Material);
	INFO(Translation.AllErrors());
	REQUIRE(Translation.bSucceeded);
	CHECK(Translation.MaterialSource.Contains(TEXT("TextureLoadVirtualPageTable")));
	// The pixel and the compute stage look the page table up differently, each through its own stack.
	CHECK(Translation.UniformTable.VTStacks.Num() == 2);

	// Textures sampled at the same coordinates share the stacks.
	AddVirtualSample(*Material, Material->GetEditorOnlyData()->EmissiveColor);
	const FTranslation Shared = Translate(*Material);
	INFO(Shared.AllErrors());
	REQUIRE(Shared.bSucceeded);
	CHECK(Shared.UniformTable.VTStacks.Num() == 2);
}

// Catches a runtime virtual texture sample whose outputs are all constants although the platform has virtual texturing.
TEST_CASE("MaterialBuild::VirtualTexture::A runtime virtual texture sample reads the texture", "[MaterialBuild][VirtualTexture]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionRuntimeVirtualTextureSample* Sample = AddExpression<UMaterialExpressionRuntimeVirtualTextureSample>(*Material);
	Sample->VirtualTexture = NewObject<URuntimeVirtualTexture>(Material.Get());
	Sample->MaterialType = Sample->VirtualTexture->GetMaterialType();
	Material->GetEditorOnlyData()->BaseColor.Connect(0, Sample);

	{
		const FVirtualTexturingScope VirtualTexturing(true);
		const FTranslation Translation = Translate(*Material);
		INFO(Translation.AllErrors());
		REQUIRE(Translation.bSucceeded);
		CHECK(Translation.MaterialSource.Contains(TEXT("TextureLoadVirtualPageTable")));
		CHECK(Translation.UniformTable.VTStacks.Num() == 2);
	}
	{
		// A platform without virtual texturing can't read the texture, and says so.
		const FVirtualTexturingScope VirtualTexturing(false);
		const FTranslation Translation = Translate(*Material);
		INFO(Translation.AllErrors());
		CHECK_FALSE(Translation.bSucceeded);
		CHECK(Translation.HasError(TEXT("Virtual texturing not supported on platform")));
	}
}

// Catches a mesh paint texture read as another virtual texture: it has no uniform of its own, and is bound by the scene.
TEST_CASE("MaterialBuild::VirtualTexture::A mesh paint texture reads the texture of the primitive", "[MaterialBuild][VirtualTexture]")
{
	const FVirtualTexturingScope VirtualTexturing(true);
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionTextureSample* Sample = AddExpression<UMaterialExpressionTextureSample>(*Material);
	Sample->TextureObject.Connect(0, AddExpression<UMaterialExpressionMeshPaintTextureObject>(*Material));
	Sample->SamplerType = SAMPLERTYPE_VirtualColor;
	Sample->SamplerSource = SSM_Wrap_WorldGroupSettings;
	Material->GetEditorOnlyData()->BaseColor.Connect(0, Sample);

	const FTranslation Translation = Translate(*Material);
	INFO(Translation.AllErrors());
	REQUIRE(Translation.bSucceeded);
	CHECK(Translation.MaterialSource.Contains(TEXT("Scene.MeshPaint.PageTableTexture")));
	CHECK(Translation.MaterialSource.Contains(TEXT("Scene.MeshPaint.PhysicalTexture")));
}

// Catches a virtual texture collection translated as a bindless one, which reads other data.
TEST_CASE("MaterialBuild::VirtualTexture::A texture of a virtual collection is read through the collection", "[MaterialBuild][VirtualTexture]")
{
	const FVirtualTexturingScope VirtualTexturing(true);
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionTextureObjectFromCollection* Object = AddExpression<UMaterialExpressionTextureObjectFromCollection>(*Material);
	Object->TextureCollectionObject = NewObject<UMaterialBuildTestVirtualTextureCollection>(Material.Get());
	UMaterialExpressionTextureSample* Sample = AddExpression<UMaterialExpressionTextureSample>(*Material);
	Sample->TextureObject.Connect(0, Object);
	Sample->SamplerType = SAMPLERTYPE_VirtualColor;
	Sample->SamplerSource = SSM_Wrap_WorldGroupSettings;
	Material->GetEditorOnlyData()->BaseColor.Connect(0, Sample);

	const FTranslation Translation = Translate(*Material);
	INFO(Translation.AllErrors());
	REQUIRE(Translation.bSucceeded);
	CHECK(Translation.MaterialSource.Contains(TEXT("GetIndirectVirtualTextureUniform(")));
}

// Catches a sparse volume texture sample that no longer translates without Engine.
TEST_CASE("MaterialBuild::VirtualTexture::A sparse volume texture sample reads its page table", "[MaterialBuild][VirtualTexture]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionSparseVolumeTextureSample* Sample = AddExpression<UMaterialExpressionSparseVolumeTextureSample>(*Material);
	Sample->SparseVolumeTexture = NewObject<UStaticSparseVolumeTexture>(Material.Get());
	Material->GetEditorOnlyData()->Roughness.Connect(0, Sample);

	const FTranslation Translation = Translate(*Material);
	INFO(Translation.AllErrors());
	REQUIRE(Translation.bSucceeded);
	CHECK(Translation.MaterialSource.Contains(TEXT("SparseVolumeTextureSamplePageTable(")));
}

// The emitter and the expressions tell the kinds apart by these types, so each must come back as the value type it was made for.
TEST_CASE("MaterialBuild::VirtualTexture::Each texture kind has its own type", "[MaterialBuild][VirtualTexture]")
{
	const MaterialTranslation::ITextureKindTranslator& Translator = MaterialTranslation::GetTextureKindTranslator();
	const MIR::FType Virtual = Translator.GetType(MCT_TextureVirtual);
	const MIR::FType MeshPaint = Translator.GetType(MCT_TextureMeshPaint);
	const MIR::FType Field = Translator.GetType(MCT_MaterialCacheField);
	CHECK(Translator.GetMaterialValueType(Virtual) == MCT_TextureVirtual);
	CHECK(Translator.GetMaterialValueType(MeshPaint) == MCT_TextureMeshPaint);
	CHECK(MaterialTranslation::IsTextureKindTexture(Virtual));
	CHECK(MaterialTranslation::IsTextureKindTexture(MeshPaint));
	CHECK(Field.IsUserType());
	CHECK_FALSE(MaterialTranslation::IsTextureKindTexture(Field));
	CHECK_FALSE(MaterialTranslation::IsTextureKindCollection(Virtual));
	CHECK(Translator.GetMaterialValueType(NewObject<URuntimeVirtualTexture>(GetTransientPackage())) == MCT_TextureVirtual);
	CHECK(Translator.GetMaterialValueType(static_cast<const UObject*>(nullptr)) == MCT_Unknown);
}

} // namespace UE::MaterialBuild::Tests::Translation

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR
