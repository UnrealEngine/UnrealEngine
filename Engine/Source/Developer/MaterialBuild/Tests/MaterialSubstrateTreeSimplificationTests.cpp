// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The Substrate tree both translators share: which trees it accepts, and how it simplifies a tree that is over the budget of the
// platform. The tests fill in the operators themselves, as a translator does, so they need neither Engine nor r.Substrate.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "MaterialShared.h"
#include "MaterialTranslationTestHelpers.h"
#include "Materials/Material.h"
#include "Materials/SubstrateTranslatorCommon.h"
#include "Rendering/SubstrateMaterialShared.h"
#include "RHIShaderPlatform.h"
#include "SubstrateDefinitions.h"
#include "TestHarness.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::MaterialBuild::Tests::SubstrateTree
{

namespace
{
	// A Substrate tree built bottom-up, and the translator data that processes it. The budget is large unless a test lowers it.
	struct FTree final : public Substrate::FSubstrateTranslatorData
	{
		TStrongObjectPtr<UMaterial> Material = Translation::NewMaterial();
		FMaterialCompilationOutput CompilationOutput;
		Substrate::FSubstrateCompilationContext Context;
		TArray<FString> Errors;

		explicit FTree(Substrate::ESubstrateCompilationContext ContextIndex = Substrate::SCC_Default)
			: Context(ContextIndex)
		{
			Initialize(Material.Get(), CompilationOutput, SP_PCD3D_SM6, EMaterialQualityLevel::High);
			SubstrateCompilationConfig.BytesPerPixelOverride = 200;
			SubstrateCompilationConfig.ClosuresPerPixelOverride = 64;
		}

		virtual void Errorf(const FString& Format) override
		{
			Errors.Add(Format);
		}

		FSubstrateOperator& operator[](int32 Index)
		{
			return Context.SubstrateMaterialExpressionRegisteredOperators[Index];
		}

		const FSubstrateMaterialCompilationOutput& Output() const
		{
			return CompilationOutput.SubstrateMaterialCompilationOutput;
		}

		int32 BSDF(int32 BSDFType = SUBSTRATE_BSDF_TYPE_SLAB, ESubstrateBsdfFeature Features = ESubstrateBsdfFeature::None)
		{
			const int32 Index = Operator(SUBSTRATE_OPERATOR_BSDF, INDEX_NONE);
			(*this)[Index].BSDFType = BSDFType;
			(*this)[Index].BSDFFeatures = Features;
			return Index;
		}

		// Left and Right are the operators feeding this one.
		int32 Operator(int32 OperatorType, int32 Left, int32 Right = INDEX_NONE)
		{
			const int32 Index = Context.SubstrateMaterialExpressionRegisteredOperators.Num();
			FSubstrateOperator& Added = Context.SubstrateMaterialExpressionRegisteredOperators.AddDefaulted_GetRef();
			Added.OperatorType = OperatorType;
			Added.Index = Index;
			Added.ParentIndex = INDEX_NONE;
			Added.LeftIndex = Left;
			Added.RightIndex = Right;
			Added.BSDFIndex = INDEX_NONE;
			for (const int32 Input : { Left, Right })
			{
				if (Input != INDEX_NONE)
				{
					(*this)[Input].ParentIndex = Index;
				}
			}
			return Index;
		}

		// NumBSDFs slabs mixed one after the other. Returns the last mix, the root.
		int32 MixOfSlabs(int32 NumBSDFs)
		{
			int32 Root = BSDF();
			for (int32 Index = 1; Index < NumBSDFs; ++Index)
			{
				const int32 Slab = BSDF();
				Root = Operator(SUBSTRATE_OPERATOR_HORIZONTAL, Root, Slab);
			}
			return Root;
		}

		bool Process()
		{
			return Context.SubstrateGenerateDerivedMaterialOperatorData(*this);
		}

		bool HasError(const TCHAR* Text) const
		{
			return Errors.ContainsByPredicate([Text](const FString& Error) { return Error.Contains(Text, ESearchCase::CaseSensitive); });
		}
	};
}

// Catches: simplifying the wrong layer first, or more of the material than the budget needs, which changes how it looks. Also
// catches a simplified tree that keeps the layer positions or depths of the original.
TEST_CASE("MaterialBuild::SubstrateTree::A layered material over budget loses its deepest layers first", "[MaterialBuild][SubstrateTree]")
{
	FTree Tree;
	const int32 Middle = Tree.BSDF();
	const int32 Bottom = Tree.BSDF();
	// The deep operator has the lower index, so an order by index would blend the root first.
	const int32 Deep = Tree.Operator(SUBSTRATE_OPERATOR_VERTICAL, Middle, Bottom);
	const int32 Top = Tree.BSDF();
	const int32 Root = Tree.Operator(SUBSTRATE_OPERATOR_VERTICAL, Top, Deep);

	SECTION("All layers fit")
	{
		Tree.SubstrateCompilationConfig.ClosuresPerPixelOverride = 3;
		REQUIRE(Tree.Process());
		CHECK(Tree.Output().SubstrateClosureCount == 3);
		CHECK(Tree.Output().bMaterialOutOfBudgetHasBeenSimplified == 0);
		CHECK(Tree[Root].OperatorType == SUBSTRATE_OPERATOR_VERTICAL);
		CHECK(Tree[Deep].OperatorType == SUBSTRATE_OPERATOR_VERTICAL);
		CHECK(Tree[Root].MaxDistanceFromLeaves == 2);

		// The closures are numbered from the top layer down.
		CHECK(Tree[Top].BSDFIndex == 0);
		CHECK(Tree[Middle].BSDFIndex == 1);
		CHECK(Tree[Bottom].BSDFIndex == 2);
		CHECK(Tree[Top].LayerDepth == 0);
		CHECK(Tree[Middle].LayerDepth == 1);
		CHECK(Tree[Bottom].LayerDepth == 2);
		CHECK((Tree[Top].bIsTop && !Tree[Top].bIsBottom));
		CHECK((!Tree[Middle].bIsTop && !Tree[Middle].bIsBottom));
		CHECK((!Tree[Bottom].bIsTop && Tree[Bottom].bIsBottom));
		CHECK(Tree.bSubstrateMaterialOutputOpaqueRoughRefractions);
	}
	SECTION("One closure too many blends the two deepest layers")
	{
		Tree.SubstrateCompilationConfig.ClosuresPerPixelOverride = 2;
		REQUIRE(Tree.Process());
		CHECK(Tree.Output().SubstrateClosureCount == 2);
		CHECK(Tree.Output().bMaterialOutOfBudgetHasBeenSimplified != 0);
		CHECK(Tree.Output().RequestedClosurePerPixel == 3);
		CHECK(Tree.Output().PlatformClosurePixel == 2);

		CHECK(Tree[Root].OperatorType == SUBSTRATE_OPERATOR_VERTICAL);
		CHECK(Tree[Root].MaxDistanceFromLeaves == 1);
		CHECK(Tree[Deep].OperatorType == SUBSTRATE_OPERATOR_BSDF);
		CHECK(Tree[Deep].bRootOfParameterBlendingSubTree);
		CHECK(Tree[Deep].BSDFIndex == 1);
		CHECK_FALSE(Tree[Top].IsDiscarded());
		CHECK(Tree[Middle].IsDiscarded());
		CHECK(Tree[Bottom].IsDiscarded());

		// The blended layers all take the place of the one that is left.
		for (const int32 Index : { Deep, Middle, Bottom })
		{
			INFO(Index);
			CHECK(Tree[Index].LayerDepth == 1);
			CHECK((!Tree[Index].bIsTop && Tree[Index].bIsBottom));
		}
		CHECK(Tree.bSubstrateMaterialOutputOpaqueRoughRefractions);
	}
	SECTION("A budget of one closure blends everything")
	{
		Tree.SubstrateCompilationConfig.ClosuresPerPixelOverride = 1;
		REQUIRE(Tree.Process());
		CHECK(Tree.Output().SubstrateClosureCount == 1);
		CHECK(Tree[Root].OperatorType == SUBSTRATE_OPERATOR_BSDF);
		CHECK(Tree[Root].BSDFIndex == 0);
		CHECK((Tree[Root].bIsTop && Tree[Root].bIsBottom));
		CHECK(Tree.Output().RootOperatorIndex == Root);
		// No layer is left that could refract another one.
		CHECK_FALSE(Tree.bSubstrateMaterialOutputOpaqueRoughRefractions);
	}
	CHECK(Tree.Errors.IsEmpty());
}

// Catches: a material failing to compile although it fits without its features, or compiling although it can never fit.
TEST_CASE("MaterialBuild::SubstrateTree::A blended material still over budget loses its features, then fails", "[MaterialBuild][SubstrateTree]")
{
	FTree Tree;
	const int32 Left = Tree.BSDF(SUBSTRATE_BSDF_TYPE_SLAB, ESubstrateBsdfFeature::Fuzz);
	const int32 Right = Tree.BSDF(SUBSTRATE_BSDF_TYPE_SLAB, ESubstrateBsdfFeature::Fuzz);
	const int32 Root = Tree.Operator(SUBSTRATE_OPERATOR_HORIZONTAL, Left, Right);
	Tree[Root].BSDFFeatures = ESubstrateBsdfFeature::Fuzz;

	// A slab without features takes a header and one uint of data.
	constexpr int16 SimpleSlabBytes = 2 * sizeof(uint32);
	SECTION("Without features it fits")
	{
		Tree.SubstrateCompilationConfig.BytesPerPixelOverride = SimpleSlabBytes;
		REQUIRE(Tree.Process());
		CHECK(Tree.Errors.IsEmpty());
		CHECK(Tree[Root].BSDFFeatures == ESubstrateBsdfFeature::None);
		CHECK(Tree.Output().SubstrateMaterialBsdfFeatures == ESubstrateBsdfFeature::None);
		CHECK(Tree.Output().SubstrateMaterialType == SUBSTRATE_MATERIAL_TYPE_SIMPLE);
		CHECK(Tree.Output().SubstrateUintPerPixel == 2);
		CHECK(Tree.Output().bMaterialOutOfBudgetHasBeenSimplified != 0);
	}
	SECTION("With less than that it fails")
	{
		Tree.SubstrateCompilationConfig.BytesPerPixelOverride = SimpleSlabBytes - 1;
		CHECK_FALSE(Tree.Process());
		CHECK(Tree.Errors.Num() == 1);
		CHECK(Tree.HasError(TEXT("could not be simplified to fit")));
	}
	SECTION("With enough room it keeps them")
	{
		REQUIRE(Tree.Process());
		CHECK(Tree.Errors.IsEmpty());
		CHECK(Tree.Output().SubstrateMaterialBsdfFeatures == ESubstrateBsdfFeature::Fuzz);
		CHECK(Tree.Output().SubstrateClosureCount == 2);
	}
}

// Catches: the fully simplified version keeping several closures, or overwriting what the normal version reports to the renderer.
TEST_CASE("MaterialBuild::SubstrateTree::The fully simplified version is one closure and reports nothing", "[MaterialBuild][SubstrateTree]")
{
	FTree Tree(Substrate::SCC_FullySimplified);
	const int32 Root = Tree.MixOfSlabs(3);
	Tree.CompilationOutput.SubstrateMaterialCompilationOutput.SubstrateClosureCount = 7;
	REQUIRE(Tree.Process());
	CHECK(Tree.Errors.IsEmpty());
	CHECK(Tree.Context.SubstrateMaterialEffectiveClosureCount == 1);
	CHECK(Tree[Root].OperatorType == SUBSTRATE_OPERATOR_BSDF);
	CHECK(Tree.Output().SubstrateClosureCount == 7);
}

// Catches: more operators than the shader's tree can hold being accepted, or blended operators counting towards that limit.
TEST_CASE("MaterialBuild::SubstrateTree::Only operators that are not blended count towards the limit", "[MaterialBuild][SubstrateTree]")
{
	FTree Tree;
	static_assert(SUBSTRATE_MAX_OPERATOR_COUNT == 15, "The trees below are built for this limit.");
	const int32 Mix = Tree.MixOfSlabs(8);
	SECTION("The limit is allowed")
	{
		CHECK(Tree.Process());
		CHECK(Tree.Errors.IsEmpty());
	}
	SECTION("One more is an error")
	{
		Tree.Operator(SUBSTRATE_OPERATOR_WEIGHT, Mix);
		CHECK_FALSE(Tree.Process());
		CHECK(Tree.Errors.Num() == 1);
		CHECK(Tree.HasError(TEXT("have too many Substrate Operators")));
	}
	SECTION("One more with parameter blending is allowed")
	{
		const int32 Root = Tree.Operator(SUBSTRATE_OPERATOR_WEIGHT, Mix);
		Tree[Root].bNodeRequestParameterBlending = true;
		CHECK(Tree.Process());
		CHECK(Tree.Errors.IsEmpty());
		CHECK(Tree.Output().SubstrateClosureCount == 1);
	}
}

// Catches: a tree with more operators than the editor's copy can hold writing past the end of that copy.
TEST_CASE("MaterialBuild::SubstrateTree::A tree too large for the editor has no root to show", "[MaterialBuild][SubstrateTree]")
{
	FTree Tree;
	static_assert(SUBSTRATE_COMPILATION_OUTPUT_MAX_OPERATOR == 24, "The trees below are built for this limit.");
	SECTION("The limit is allowed")
	{
		const int32 Mix = Tree.MixOfSlabs(12);
		const int32 Root = Tree.Operator(SUBSTRATE_OPERATOR_WEIGHT, Mix);
		Tree[Root].bNodeRequestParameterBlending = true;
		REQUIRE(Tree.Process());
		CHECK(Tree.Output().RootOperatorIndex == Root);
		CHECK(Tree.Output().Operators[Root].LeftIndex == Mix);
	}
	SECTION("One more has no root")
	{
		const int32 Root = Tree.MixOfSlabs(13);
		Tree[Root].bNodeRequestParameterBlending = true;
		REQUIRE(Tree.Process());
		CHECK(Tree.Output().RootOperatorIndex == INDEX_NONE);
	}
	CHECK(Tree.Errors.IsEmpty());
	CHECK(Tree.Output().SubstrateClosureCount == 1);
}

// Catches: an incomplete or unsupported graph reaching the shader compiler or a check, instead of an error that names the node.
TEST_CASE("MaterialBuild::SubstrateTree::A tree that cannot be shaded is an error", "[MaterialBuild][SubstrateTree]")
{
	FTree Tree;
	const TCHAR* ExpectedError = nullptr;
	SECTION("No operators")
	{
		ExpectedError = TEXT("Could not find any Substrate operators or BSDFs");
	}
	SECTION("No first input")
	{
		Tree.Operator(SUBSTRATE_OPERATOR_WEIGHT, INDEX_NONE);
		ExpectedError = TEXT("is missing its first input");
	}
	SECTION("No second input")
	{
		Tree.Operator(SUBSTRATE_OPERATOR_ADD, Tree.BSDF());
		ExpectedError = TEXT("is missing its second input");
	}
	SECTION("Hair mixed with a slab")
	{
		const int32 Hair = Tree.BSDF(SUBSTRATE_BSDF_TYPE_HAIR);
		Tree.Operator(SUBSTRATE_OPERATOR_HORIZONTAL, Hair, Tree.BSDF());
		ExpectedError = TEXT("Operator Horizontal cannot be used with the following data flowing through {Hair }");
	}
	SECTION("Unlit made a decal")
	{
		const int32 Decal = Tree.Operator(SUBSTRATE_OPERATOR_WEIGHT, Tree.BSDF(SUBSTRATE_BSDF_TYPE_UNLIT));
		Tree[Decal].SubUsage = SUBSTRATE_OPERATOR_SUBUSAGE_DECAL;
		ExpectedError = TEXT("Operator ConvertToDecal cannot be used with the following data flowing through {Unlit }");
	}
	SECTION("A metallic correction below a layer")
	{
		const int32 Correction = Tree.Operator(SUBSTRATE_OPERATOR_METALLICCORRECTION, Tree.BSDF());
		Tree.Operator(SUBSTRATE_OPERATOR_VERTICAL, Correction, Tree.BSDF());
		ExpectedError = TEXT("Operator Vertical cannot be used with the following operators flowing through {MetallicCorrection }");
	}
	CHECK_FALSE(Tree.Process());
	INFO(FString::Join(Tree.Errors, TEXT(" | ")));
	CHECK(Tree.HasError(ExpectedError));
}

// Catches: a select without parameter blending, which the shader cannot evaluate, translating without an error.
TEST_CASE("MaterialBuild::SubstrateTree::A select needs parameter blending", "[MaterialBuild][SubstrateTree]")
{
	FTree Tree;
	const int32 Hair = Tree.BSDF(SUBSTRATE_BSDF_TYPE_HAIR);
	const int32 Select = Tree.Operator(SUBSTRATE_OPERATOR_SELECT, Hair, Tree.BSDF());
	SECTION("Without")
	{
		Tree.Process();
		CHECK(Tree.HasError(TEXT("Select node can only be parameter blended")));
	}
	SECTION("With")
	{
		Tree[Select].bNodeRequestParameterBlending = true;
		CHECK(Tree.Process());
		CHECK(Tree.Errors.IsEmpty());
		CHECK(Tree.Output().MaterialType == SUBSTRATE_MATERIAL_TYPE_MULTIPLEBSDFS);
	}
}

// Catches: a material put in a cheaper shading path than it needs, which drops its features, its weight or its lower layers.
TEST_CASE("MaterialBuild::SubstrateTree::The shading path follows the features, the weight and the layers", "[MaterialBuild][SubstrateTree]")
{
	FTree Tree;
	int32 Expected = SUBSTRATE_MATERIAL_TYPE_COMPLEX;
	SECTION("A plain slab is simple")
	{
		Tree.BSDF();
		Expected = SUBSTRATE_MATERIAL_TYPE_SIMPLE;
	}
	SECTION("A slab with fuzz is single")
	{
		Tree.BSDF(SUBSTRATE_BSDF_TYPE_SLAB, ESubstrateBsdfFeature::Fuzz);
		Expected = SUBSTRATE_MATERIAL_TYPE_SINGLE;
	}
	SECTION("A slab with anisotropy is complex")
	{
		Tree.BSDF(SUBSTRATE_BSDF_TYPE_SLAB, ESubstrateBsdfFeature::Anisotropy);
	}
	SECTION("A slab with a weight is complex")
	{
		Tree.Operator(SUBSTRATE_OPERATOR_WEIGHT, Tree.BSDF());
	}
	SECTION("A weight inside a blended tree still counts")
	{
		const int32 Weight = Tree.Operator(SUBSTRATE_OPERATOR_WEIGHT, Tree.BSDF());
		const int32 Mix = Tree.Operator(SUBSTRATE_OPERATOR_HORIZONTAL, Weight, Tree.BSDF());
		Tree[Mix].bNodeRequestParameterBlending = true;
	}
	SECTION("Two blended slabs are simple")
	{
		Tree[Tree.MixOfSlabs(2)].bNodeRequestParameterBlending = true;
		Expected = SUBSTRATE_MATERIAL_TYPE_SIMPLE;
	}
	SECTION("Two slabs are complex")
	{
		Tree.MixOfSlabs(2);
	}
	SECTION("Hair is complex")
	{
		Tree.BSDF(SUBSTRATE_BSDF_TYPE_HAIR);
	}
	REQUIRE(Tree.Process());
	CHECK(Tree.Errors.IsEmpty());
	CHECK(Tree.Output().SubstrateMaterialType == Expected);
}

// Catches: a toon or six-axis volume material with a blend mode its BSDF cannot be composited with compiling without an error.
TEST_CASE("MaterialBuild::SubstrateTree::Toon and six-axis volumes reject blend modes they do not support", "[MaterialBuild][SubstrateTree]")
{
	struct FCase
	{
		int32 BSDFType;
		EBlendMode BlendMode;
		ETranslucencyLightingMode LightingMode;
		// Null if the material is valid.
		const TCHAR* Error;
	};
	const FCase Cases[] =
	{
		{ SUBSTRATE_BSDF_TYPE_TOON, BLEND_Opaque, TLM_VolumetricNonDirectional, nullptr },
		{ SUBSTRATE_BSDF_TYPE_TOON, BLEND_Translucent, TLM_SurfacePerPixelLighting, nullptr },
		{ SUBSTRATE_BSDF_TYPE_TOON, BLEND_Translucent, TLM_VolumetricNonDirectional, TEXT("must use Surface Per Pixel Lighting") },
		{ SUBSTRATE_BSDF_TYPE_TOON, BLEND_Additive, TLM_SurfacePerPixelLighting, TEXT("can only be lit, not additive") },
		{ SUBSTRATE_BSDF_TYPE_TOON, BLEND_TranslucentColoredTransmittance, TLM_SurfacePerPixelLighting, TEXT("Toon materials do not support colored transmittance") },
		{ SUBSTRATE_BSDF_TYPE_VOLUMETRIC6AXIS, BLEND_TranslucentGreyTransmittance, TLM_VolumetricNonDirectional, nullptr },
		{ SUBSTRATE_BSDF_TYPE_VOLUMETRIC6AXIS, BLEND_AlphaComposite, TLM_VolumetricNonDirectional, nullptr },
		{ SUBSTRATE_BSDF_TYPE_VOLUMETRIC6AXIS, BLEND_Opaque, TLM_VolumetricNonDirectional, TEXT("can only use TranslucentGreyTransmittance or Composite") },
		{ SUBSTRATE_BSDF_TYPE_VOLUMETRIC6AXIS, BLEND_TranslucentColoredTransmittance, TLM_VolumetricNonDirectional, TEXT("Volumetric6Axis materials do not support colored transmittance") },
	};
	for (const FCase& Case : Cases)
	{
		FTree Tree;
		Tree.Material->BlendMode = Case.BlendMode;
		Tree.Material->TranslucencyLightingMode = Case.LightingMode;
		Tree.BSDF(Case.BSDFType);
		Tree.Process();
		INFO("BSDF type " << Case.BSDFType << ", blend mode " << int32(Case.BlendMode) << ", lighting mode " << int32(Case.LightingMode));
		INFO(FString::Join(Tree.Errors, TEXT(" | ")));
		CHECK((Case.Error ? Tree.HasError(Case.Error) : Tree.Errors.IsEmpty()));
	}
}

} // namespace UE::MaterialBuild::Tests::SubstrateTree

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR
