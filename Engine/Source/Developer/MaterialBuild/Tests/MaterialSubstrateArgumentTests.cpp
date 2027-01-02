// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Which argument of the shader function each pin of a Substrate expression ends up in. The arguments are only numbered, so
// two that are swapped compile and render wrong. Every pin gets a value of its own here.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "MaterialShared.h"
#include "MaterialSubstrateBSDFTestHelpers.h"
#include "MaterialTranslationTestHelpers.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant2Vector.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionMakeMaterialAttributes.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/Translation/MaterialEmitter.h"
#include "Materials/Translation/MaterialSubstrateBSDF.h"
#include "MIR/MIRValues.h"
#include "SubstrateDefinitions.h"
#include "TestHarness.h"

namespace UE::MaterialBuild::Tests::SubstrateArguments
{

using Translation::AddExpression;
using Translation::InspectBSDF;

namespace
{
	// Connects a constant to the pin. A pin that takes a color gets the value in each component.
	void Connect(UMaterial& Material, FExpressionInput& Pin, float Value)
	{
		UMaterialExpressionConstant* Constant = AddExpression<UMaterialExpressionConstant>(Material);
		Constant->R = Value;
		Pin.Connect(0, Constant);
	}

	void ConnectDirection(UMaterial& Material, FExpressionInput& Pin, const FVector3f& Direction)
	{
		UMaterialExpressionConstant3Vector* Constant = AddExpression<UMaterialExpressionConstant3Vector>(Material);
		Constant->Constant = FLinearColor(Direction.X, Direction.Y, Direction.Z);
		Pin.Connect(0, Constant);
	}

	bool IsColor(FMaterialEmitter& Em, const MIR::FValue* Argument, float Value)
	{
		return Argument->Equals(Em.ConstantFloat3(FVector3f(Value)));
	}

	// Whether the argument is the connected direction, moved from tangent to world space.
	bool IsWorldDirection(FMaterialEmitter& Em, const MIR::FValue* Argument, const FVector3f& Direction)
	{
		return Argument->Equals(Em.TransformVector(Em.ConstantFloat3(Direction), MCB_Tangent, MCB_World, false));
	}

	const FVector3f DirectionX(1.0f, 0.0f, 0.0f);
	const FVector3f DirectionY(0.0f, 1.0f, 0.0f);
	const FVector3f DirectionZ(0.0f, 0.0f, 1.0f);
}

// Catches: a pin of a converted legacy material read into another pin's argument, and the normal or tangent of the BSDF
// pointing at another argument, which the tree simplification would then overwrite with a blended normal.
TEST_CASE("MaterialBuild::SubstrateArguments::Each pin of a converted material has its own argument", "[MaterialBuild][SubstrateArguments]")
{
	const TStrongObjectPtr<UMaterial> Material = Translation::NewMaterial();
	// An opaque material does not read its opacity.
	Material->BlendMode = BLEND_Translucent;

	SECTION("From the pins of the shading models node")
	{
		UMaterialExpressionSubstrateShadingModels* Node = AddExpression<UMaterialExpressionSubstrateShadingModels>(*Material);
		Connect(*Material, Node->BaseColor, 0.01f);
		Connect(*Material, Node->Specular, 0.02f);
		Connect(*Material, Node->Metallic, 0.03f);
		Connect(*Material, Node->Roughness, 0.04f);
		Connect(*Material, Node->Anisotropy, 0.05f);
		Connect(*Material, Node->SubSurfaceColor, 0.06f);
		Connect(*Material, Node->ClearCoat, 0.07f);
		Connect(*Material, Node->ClearCoatRoughness, 0.08f);
		Connect(*Material, Node->EmissiveColor, 0.09f);
		Connect(*Material, Node->Opacity, 0.10f);
		Connect(*Material, Node->TransmittanceColor, 0.11f);
		Connect(*Material, Node->ThinTranslucentSurfaceCoverage, 0.12f);
		Connect(*Material, Node->WaterScatteringCoefficients, 0.13f);
		Connect(*Material, Node->WaterAbsorptionCoefficients, 0.14f);
		Connect(*Material, Node->WaterPhaseG, 0.15f);
		Connect(*Material, Node->ColorScaleBehindWater, 0.16f);
		ConnectDirection(*Material, Node->Normal, DirectionX);
		ConnectDirection(*Material, Node->Tangent, DirectionY);
		ConnectDirection(*Material, Node->ClearCoatNormal, DirectionZ);
		InspectBSDF(*Material, Node, [](FMaterialEmitter& Em, const FSubstrateBSDFExtern& BSDF, TConstArrayView<MIR::FValue*> Arguments)
		{
			REQUIRE(Arguments.Num() == 22);
			CHECK(IsColor(Em, Arguments[0], 0.01f));
			CHECK(Arguments[1]->EqualsConstant(0.02f));
			CHECK(Arguments[2]->EqualsConstant(0.03f));
			CHECK(Arguments[3]->EqualsConstant(0.04f));
			CHECK(Arguments[4]->EqualsConstant(0.05f));
			CHECK(IsColor(Em, Arguments[5], 0.06f));
			CHECK(Arguments[7]->EqualsConstant(0.07f));
			CHECK(Arguments[8]->EqualsConstant(0.08f));
			CHECK(IsColor(Em, Arguments[9], 0.09f));
			CHECK(Arguments[10]->EqualsConstant(0.10f));
			CHECK(IsColor(Em, Arguments[11], 0.11f));
			CHECK(Arguments[12]->EqualsConstant(0.12f));
			CHECK(IsColor(Em, Arguments[13], 0.13f));
			CHECK(IsColor(Em, Arguments[14], 0.14f));
			CHECK(Arguments[15]->EqualsConstant(0.15f));
			CHECK(IsColor(Em, Arguments[16], 0.16f));
			CHECK(BSDF.NormalArgument == 18);
			CHECK(BSDF.TangentArgument == 19);
			CHECK(BSDF.CoatNormalArgument == 20);
			CHECK(IsWorldDirection(Em, Arguments[18], DirectionX));
			CHECK(IsWorldDirection(Em, Arguments[19], DirectionY));
			CHECK(IsWorldDirection(Em, Arguments[20], DirectionZ));
			// Without a custom tangent the eye's iris takes the normal.
			CHECK(IsWorldDirection(Em, Arguments[21], DirectionX));
		});
	}

	SECTION("From material attributes")
	{
		UMaterialExpressionMakeMaterialAttributes* Make = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Material);
		Connect(*Material, Make->BaseColor, 0.01f);
		Connect(*Material, Make->Specular, 0.02f);
		Connect(*Material, Make->Metallic, 0.03f);
		Connect(*Material, Make->Roughness, 0.04f);
		Connect(*Material, Make->Anisotropy, 0.05f);
		Connect(*Material, Make->SubsurfaceColor, 0.06f);
		Connect(*Material, Make->ClearCoat, 0.07f);
		Connect(*Material, Make->ClearCoatRoughness, 0.08f);
		Connect(*Material, Make->EmissiveColor, 0.09f);
		Connect(*Material, Make->Opacity, 0.10f);
		ConnectDirection(*Material, Make->Normal, DirectionX);
		ConnectDirection(*Material, Make->Tangent, DirectionY);
		UMaterialExpressionSubstrateConvertMaterialAttributes* Node = AddExpression<UMaterialExpressionSubstrateConvertMaterialAttributes>(*Material);
		Node->MaterialAttributes.Connect(0, Make);
		Connect(*Material, Node->WaterScatteringCoefficients, 0.13f);
		Connect(*Material, Node->WaterAbsorptionCoefficients, 0.14f);
		Connect(*Material, Node->WaterPhaseG, 0.15f);
		Connect(*Material, Node->ColorScaleBehindWater, 0.16f);
		InspectBSDF(*Material, Node, [](FMaterialEmitter& Em, const FSubstrateBSDFExtern& BSDF, TConstArrayView<MIR::FValue*> Arguments)
		{
			REQUIRE(Arguments.Num() == 22);
			CHECK(IsColor(Em, Arguments[0], 0.01f));
			CHECK(Arguments[1]->EqualsConstant(0.02f));
			CHECK(Arguments[2]->EqualsConstant(0.03f));
			CHECK(Arguments[3]->EqualsConstant(0.04f));
			CHECK(Arguments[4]->EqualsConstant(0.05f));
			// This attribute has four components.
			CHECK(IsColor(Em, Em.Swizzle(Arguments[5], MIR::FSwizzleMask::XYZ()), 0.06f));
			CHECK(Arguments[7]->EqualsConstant(0.07f));
			CHECK(Arguments[8]->EqualsConstant(0.08f));
			CHECK(IsColor(Em, Arguments[9], 0.09f));
			CHECK(Arguments[10]->EqualsConstant(0.10f));
			CHECK(IsColor(Em, Arguments[13], 0.13f));
			CHECK(IsColor(Em, Arguments[14], 0.14f));
			CHECK(Arguments[15]->EqualsConstant(0.15f));
			CHECK(IsColor(Em, Arguments[16], 0.16f));
			CHECK(BSDF.NormalArgument == 18);
			CHECK(BSDF.TangentArgument == 19);
			CHECK(IsWorldDirection(Em, Arguments[18], DirectionX));
			CHECK(IsWorldDirection(Em, Arguments[19], DirectionY));
			// Attributes carry neither a clear coat normal nor a custom tangent.
			CHECK(IsWorldDirection(Em, Arguments[20], DirectionX));
			CHECK(IsWorldDirection(Em, Arguments[21], DirectionX));
		});
	}
}

// Catches: a color, direction or UV of a slab read into another argument, or its fuzz ignoring the roughness of its own.
TEST_CASE("MaterialBuild::SubstrateArguments::The colors and directions of a slab have their own argument", "[MaterialBuild][SubstrateArguments]")
{
	const TStrongObjectPtr<UMaterial> Material = Translation::NewMaterial();
	UMaterialExpressionSubstrateSlabBSDF* Slab = AddExpression<UMaterialExpressionSubstrateSlabBSDF>(*Material);
	Connect(*Material, Slab->DiffuseAlbedo, 0.01f);
	Connect(*Material, Slab->F0, 0.02f);
	Connect(*Material, Slab->F90, 0.03f);
	Connect(*Material, Slab->Roughness, 0.04f);
	// Only an anisotropic slab reads its tangent.
	Connect(*Material, Slab->Anisotropy, 0.05f);
	Connect(*Material, Slab->FuzzAmount, 0.06f);
	Connect(*Material, Slab->FuzzColor, 0.07f);
	Connect(*Material, Slab->FuzzRoughness, 0.08f);
	ConnectDirection(*Material, Slab->Normal, DirectionX);
	ConnectDirection(*Material, Slab->Tangent, DirectionY);
	UMaterialExpressionConstant2Vector* GlintUV = AddExpression<UMaterialExpressionConstant2Vector>(*Material);
	GlintUV->R = 0.09f;
	GlintUV->G = 0.10f;
	Slab->GlintUV.Connect(0, GlintUV);
	InspectBSDF(*Material, Slab, [](FMaterialEmitter& Em, const FSubstrateBSDFExtern& BSDF, TConstArrayView<MIR::FValue*> Arguments)
	{
		REQUIRE(Arguments.Num() == (int32)ESubstrateSlabArgument::Num + 1);
		CHECK(IsColor(Em, Arguments[(int32)ESubstrateSlabArgument::DiffuseAlbedo], 0.01f));
		CHECK(IsColor(Em, Arguments[(int32)ESubstrateSlabArgument::F0], 0.02f));
		CHECK(IsColor(Em, Arguments[(int32)ESubstrateSlabArgument::F90], 0.03f));
		CHECK(IsColor(Em, Arguments[(int32)ESubstrateSlabArgument::FuzzColor], 0.07f));
		CHECK(Arguments[(int32)ESubstrateSlabArgument::FuzzRoughness]->EqualsConstant(0.08f));
		CHECK(Arguments[(int32)ESubstrateSlabArgument::GlintUV]->Equals(Em.ConstantFloat2(FVector2f(0.09f, 0.10f))));
		REQUIRE(Arguments.IsValidIndex(BSDF.NormalArgument));
		CHECK(IsWorldDirection(Em, Arguments[BSDF.NormalArgument], DirectionX));
		REQUIRE(Arguments.IsValidIndex(BSDF.TangentArgument));
		CHECK(IsWorldDirection(Em, Arguments[BSDF.TangentArgument], DirectionY));
	});
}

// Catches: the normals of the cornea, the iris and the iris plane being swapped, which moves the highlight or the caustic.
TEST_CASE("MaterialBuild::SubstrateArguments::Each normal of an eye has its own argument", "[MaterialBuild][SubstrateArguments]")
{
	const TStrongObjectPtr<UMaterial> Material = Translation::NewMaterial();
	UMaterialExpressionSubstrateEyeBSDF* Eye = AddExpression<UMaterialExpressionSubstrateEyeBSDF>(*Material);
	Connect(*Material, Eye->DiffuseColor, 0.01f);
	ConnectDirection(*Material, Eye->IrisNormal, DirectionX);
	ConnectDirection(*Material, Eye->IrisPlaneNormal, DirectionY);
	ConnectDirection(*Material, Eye->CorneaNormal, DirectionZ);
	InspectBSDF(*Material, Eye, [](FMaterialEmitter& Em, const FSubstrateBSDFExtern& BSDF, TConstArrayView<MIR::FValue*> Arguments)
	{
		REQUIRE(Arguments.Num() == 9);
		CHECK(IsColor(Em, Arguments[0], 0.01f));
		CHECK(IsWorldDirection(Em, Arguments[4], DirectionX));
		CHECK(IsWorldDirection(Em, Arguments[5], DirectionY));
		CHECK(BSDF.NormalArgument == 8);
		CHECK(IsWorldDirection(Em, Arguments[8], DirectionZ));
	});
}

} // namespace UE::MaterialBuild::Tests::SubstrateArguments

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR
