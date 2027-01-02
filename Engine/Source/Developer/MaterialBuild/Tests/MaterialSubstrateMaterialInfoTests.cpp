// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// What the expressions of a Front Material graph gather for the material: its Substrate shading models, connected inputs and
// profiles. The material derives its domain, shading models and cached data from it, so a wrong value cooks the wrong shaders.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "Engine/SpecularProfile.h"
#include "Engine/SubsurfaceProfile.h"
#include "Engine/ToonProfile.h"
#include "MaterialTranslationTestHelpers.h"
#include "Materials/Material.h"
#include "Materials/MaterialAttributeDefinitions.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionQualitySwitch.h"
#include "Materials/MaterialExpressionSetMaterialAttributes.h"
#include "Materials/MaterialExpressionShadingPathSwitch.h"
#include "Materials/MaterialExpressionStaticSwitch.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialFunction.h"
#include "Materials/SubstrateMaterialInfo.h"
#include "TestHarness.h"
#include "UObject/UnrealType.h"

namespace UE::MaterialBuild::Tests::Translation
{

namespace
{
	constexpr uint32 Models(std::initializer_list<ESubstrateShadingModel> ShadingModels)
	{
		uint32 Field = 0;
		for (ESubstrateShadingModel ShadingModel : ShadingModels)
		{
			Field |= 1u << (uint32)ShadingModel;
		}
		return Field;
	}

	constexpr uint64 Connected(EMaterialProperty Property)
	{
		return 1ull << (uint64)Property;
	}

	FSubstrateMaterialInfo Gather(UMaterialExpression* Expression, int32 OutputIndex = 0)
	{
		FSubstrateMaterialInfo Info(/*bGatherGuids*/ true);
		Expression->GatherSubstrateMaterialInfo(Info, OutputIndex);
		return Info;
	}

	UMaterialExpression* AddExpressionOfClass(UMaterial& Material, UClass* Class)
	{
		UMaterialExpression* Expression = NewObject<UMaterialExpression>(&Material, Class, NAME_None, RF_Transient);
		Expression->Material = &Material;
		Expression->MaterialExpressionGuid = FGuid::NewGuid();
		Material.GetEditorOnlyData()->ExpressionCollection.AddExpression(Expression);
		return Expression;
	}

	// The expression's input pins, by property name.
	TMap<FName, FExpressionInput*> GetPins(UMaterialExpression* Expression)
	{
		TMap<FName, FExpressionInput*> Pins;
		for (TFieldIterator<FStructProperty> It(Expression->GetClass()); It; ++It)
		{
			if (It->Struct->GetFName() == TEXT("ExpressionInput") && It->ArrayDim == 1)
			{
				Pins.Add(It->GetFName(), It->ContainerPtrToValuePtr<FExpressionInput>(Expression));
			}
		}
		return Pins;
	}

	void ConnectPin(UMaterialExpression* Expression, FName Pin, UMaterialExpression* Source)
	{
		FExpressionInput* Input = GetPins(Expression).FindRef(Pin);
		REQUIRE(Input != nullptr);
		Input->Connect(0, Source);
	}

	// The shading models a user can select on a converted material, and what Substrate shades them as.
	struct FLegacyShadingModel
	{
		EMaterialShadingModel Selected;
		ESubstrateShadingModel Gathered;
	};
	constexpr FLegacyShadingModel LegacyShadingModels[] =
	{
		{ MSM_Unlit, SSM_Unlit },
		{ MSM_DefaultLit, SSM_DefaultLit },
		{ MSM_Subsurface, SSM_SubsurfaceWrap },
		{ MSM_PreintegratedSkin, SSM_SubsurfaceWrap },
		{ MSM_ClearCoat, SSM_ClearCoat },
		{ MSM_SubsurfaceProfile, SSM_SubsurfaceProfile },
		{ MSM_TwoSidedFoliage, SSM_SubsurfaceThinTwoSided },
		{ MSM_Hair, SSM_Hair },
		{ MSM_Cloth, SSM_Cloth },
		{ MSM_Eye, SSM_Eye },
		{ MSM_SingleLayerWater, SSM_SingleLayerWater },
		{ MSM_ThinTranslucent, SSM_ThinTranslucent },
	};

	// The nodes that combine other Substrate nodes, and the pins those are connected to, in the order they are gathered.
	struct FOperatorClass
	{
		UClass* Class;
		TArray<FName> Pins;
		uint32 OwnModels = 0;
	};
	TArray<FOperatorClass> GetOperatorClasses()
	{
		return
		{
			{ UMaterialExpressionSubstrateHorizontalMixing::StaticClass(), { TEXT("Foreground"), TEXT("Background") } },
			{ UMaterialExpressionSubstrateVerticalLayering::StaticClass(), { TEXT("Top"), TEXT("Base") } },
			{ UMaterialExpressionSubstrateAdd::StaticClass(), { TEXT("A"), TEXT("B") } },
			{ UMaterialExpressionSubstrateSelect::StaticClass(), { TEXT("A"), TEXT("B") } },
			{ UMaterialExpressionSubstrateWeight::StaticClass(), { TEXT("A") } },
			{ UMaterialExpressionSubstrateMetallicCorrection::StaticClass(), { TEXT("A") } },
			{ UMaterialExpressionSubstrateConvertToDecal::StaticClass(), { TEXT("DecalMaterial") }, Models({ SSM_Decal }) },
		};
	}
}

// Catches: a node that reports another shading model, or one of its pins reported as another material input or not at all. The
// material then compiles for the wrong shading model, or leaves out the input.
TEST_CASE("MaterialBuild::SubstrateMaterialInfo::Each BSDF reports its shading model and connected pins", "[MaterialBuild][SubstrateMaterialInfo]")
{
	struct FCase
	{
		UClass* Class;
		ESubstrateShadingModel ShadingModel;
		// The pins that count as a material input. All other pins must not.
		TMap<FName, EMaterialProperty> Pins;
		uint64 AlwaysConnected = 0;
	};
	const FCase Cases[] =
	{
		{ UMaterialExpressionSubstrateShadingModels::StaticClass(), SSM_DefaultLit, {
			{ TEXT("BaseColor"), MP_BaseColor }, { TEXT("Metallic"), MP_Metallic }, { TEXT("Specular"), MP_Specular }, { TEXT("Roughness"), MP_Roughness },
			{ TEXT("Anisotropy"), MP_Anisotropy }, { TEXT("EmissiveColor"), MP_EmissiveColor }, { TEXT("Normal"), MP_Normal }, { TEXT("Tangent"), MP_Tangent },
			{ TEXT("SubSurfaceColor"), MP_SubsurfaceColor }, { TEXT("ClearCoat"), MP_CustomData0 }, { TEXT("ClearCoatRoughness"), MP_CustomData1 }, { TEXT("Opacity"), MP_Opacity } } },
		{ UMaterialExpressionSubstrateConvertMaterialAttributes::StaticClass(), SSM_DefaultLit, {} },
		{ UMaterialExpressionSubstrateSlabBSDF::StaticClass(), SSM_DefaultLit, {
			{ TEXT("DiffuseAlbedo"), MP_DiffuseColor }, { TEXT("F0"), MP_SpecularColor }, { TEXT("Roughness"), MP_Roughness }, { TEXT("Anisotropy"), MP_Anisotropy },
			{ TEXT("EmissiveColor"), MP_EmissiveColor }, { TEXT("Normal"), MP_Normal }, { TEXT("Tangent"), MP_Tangent }, { TEXT("SSSMFP"), MP_SubsurfaceColor } } },
		// The clear coat is parameterized by diffuse albedo and F0, which stand for a metallic that is connected.
		{ UMaterialExpressionSubstrateSimpleClearCoatBSDF::StaticClass(), SSM_ClearCoat, {
			{ TEXT("DiffuseAlbedo"), MP_BaseColor }, { TEXT("F0"), MP_Specular }, { TEXT("Roughness"), MP_Roughness }, { TEXT("Normal"), MP_Normal },
			{ TEXT("EmissiveColor"), MP_EmissiveColor } }, Connected(MP_Metallic) },
		{ UMaterialExpressionSubstrateUnlitBSDF::StaticClass(), SSM_Unlit, { { TEXT("EmissiveColor"), MP_EmissiveColor } } },
		// Hair reads its tangent from the normal input.
		{ UMaterialExpressionSubstrateHairBSDF::StaticClass(), SSM_Hair, {
			{ TEXT("BaseColor"), MP_BaseColor }, { TEXT("Specular"), MP_Specular }, { TEXT("Roughness"), MP_Roughness }, { TEXT("EmissiveColor"), MP_EmissiveColor },
			{ TEXT("Tangent"), MP_Normal } } },
		{ UMaterialExpressionSubstrateEyeBSDF::StaticClass(), SSM_Eye, {
			{ TEXT("DiffuseColor"), MP_BaseColor }, { TEXT("Roughness"), MP_Roughness }, { TEXT("CorneaNormal"), MP_Normal }, { TEXT("IrisNormal"), MP_Tangent },
			{ TEXT("IrisPlaneNormal"), MP_Tangent }, { TEXT("IrisMask"), MP_CustomData0 }, { TEXT("IrisDistance"), MP_CustomData1 }, { TEXT("EmissiveColor"), MP_EmissiveColor } } },
		{ UMaterialExpressionSubstrateSingleLayerWaterBSDF::StaticClass(), SSM_SingleLayerWater, {
			{ TEXT("BaseColor"), MP_BaseColor }, { TEXT("Metallic"), MP_Metallic }, { TEXT("Specular"), MP_Specular }, { TEXT("Roughness"), MP_Roughness },
			{ TEXT("EmissiveColor"), MP_EmissiveColor }, { TEXT("Normal"), MP_Normal } } },
		{ UMaterialExpressionSubstrateToonBSDF::StaticClass(), SSM_Toon, { { TEXT("Anisotropy"), MP_Anisotropy } } },
		{ UMaterialExpressionSubstrateVolumetricFogCloudBSDF::StaticClass(), SSM_VolumetricFogCloud, {} },
		{ UMaterialExpressionSubstrateVolumetric6AxisBSDF::StaticClass(), SSM_Volumetric6Axis, {} },
		{ UMaterialExpressionSubstrateLightFunction::StaticClass(), SSM_LightFunction, {} },
		{ UMaterialExpressionSubstratePostProcess::StaticClass(), SSM_PostProcess, {} },
		{ UMaterialExpressionSubstrateUI::StaticClass(), SSM_UI, {} },
	};
	for (const FCase& Case : Cases)
	{
		INFO(Case.Class->GetName());
		const TStrongObjectPtr<UMaterial> Material = NewMaterial();
		UMaterialExpression* Constant = AddExpression<UMaterialExpressionConstant>(*Material);
		UMaterialExpression* Expression = AddExpressionOfClass(*Material, Case.Class);

		const FSubstrateMaterialInfo Unconnected = Gather(Expression);
		CHECK(Unconnected.GetShadingModelField() == Models({ Case.ShadingModel }));
		CHECK(Unconnected.GetPropertyConnected() == Case.AlwaysConnected);
		CHECK_FALSE(Unconnected.HasShadingModelFromExpression());

		int32 NumReportedPins = 0;
		for (const TPair<FName, FExpressionInput*>& Pin : GetPins(Expression))
		{
			if (Pin.Key == TEXT("ShadingModel"))
			{
				// It also changes the shading model, which has its own test.
				continue;
			}
			INFO(Pin.Key.ToString());
			const EMaterialProperty* Property = Case.Pins.Find(Pin.Key);
			NumReportedPins += Property ? 1 : 0;
			Pin.Value->Connect(0, Constant);
			CHECK(Gather(Expression).GetPropertyConnected() == (Case.AlwaysConnected | (Property ? Connected(*Property) : 0)));
			*Pin.Value = FExpressionInput();
		}
		CHECK(NumReportedPins == Case.Pins.Num());
	}
}

// Catches: a converted material shaded as another model than the one selected on it, or the selection winning over a shading
// model the graph computes per pixel.
TEST_CASE("MaterialBuild::SubstrateMaterialInfo::The shading models node follows the selected shading model", "[MaterialBuild][SubstrateMaterialInfo]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionSubstrateShadingModels* Node = AddExpression<UMaterialExpressionSubstrateShadingModels>(*Material);
	for (const FLegacyShadingModel& ShadingModel : LegacyShadingModels)
	{
		INFO((int32)ShadingModel.Selected);
		Node->ShadingModelOverride = ShadingModel.Selected;
		const FSubstrateMaterialInfo Info = Gather(Node);
		CHECK(Info.GetShadingModelField() == Models({ ShadingModel.Gathered }));
		CHECK_FALSE(Info.HasShadingModelFromExpression());
		CHECK(Info.CountSubsurfaceProfiles() == 0);
	}

	Node->ShadingModel.Connect(0, AddExpression<UMaterialExpressionConstant>(*Material));
	const TStrongObjectPtr<USubsurfaceProfile> Profile(NewObject<USubsurfaceProfile>());
	Node->SubsurfaceProfile = Profile.Get();
	const FSubstrateMaterialInfo Info = Gather(Node);
	CHECK(Info.GetShadingModelField() == 0);
	CHECK(Info.HasShadingModelFromExpression());
	CHECK(Info.GetPropertyConnected() == Connected(MP_ShadingModel));
	REQUIRE(Info.CountSubsurfaceProfiles() == 1);
	CHECK(Info.GetSubsurfaceProfile(0) == Profile.Get());
}

// Catches: a material attributes conversion that loses the attributes its material sets, which are not pins of the node, or that
// shades with another model than the selected one.
TEST_CASE("MaterialBuild::SubstrateMaterialInfo::The attributes conversion reports the attributes its material sets", "[MaterialBuild][SubstrateMaterialInfo]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionSetMaterialAttributes* Set = AddExpression<UMaterialExpressionSetMaterialAttributes>(*Material);
	Set->Inputs.SetNum(2);
	UMaterialExpressionSubstrateConvertMaterialAttributes* Convert = AddExpression<UMaterialExpressionSubstrateConvertMaterialAttributes>(*Material);

	for (EMaterialProperty Property : { MP_BaseColor, MP_Metallic, MP_Specular, MP_Roughness, MP_EmissiveColor, MP_Normal, MP_Tangent,
		MP_SubsurfaceColor, MP_CustomData0, MP_CustomData1, MP_Opacity })
	{
		INFO((int32)Property);
		Set->AttributeSetTypes = { FMaterialAttributeDefinitions::GetID(Property) };
		CHECK(Gather(Convert).GetPropertyConnected() == Connected(Property));
	}

	// Anisotropy makes the shader more expensive, so it only counts when a value is connected to it.
	Set->AttributeSetTypes = { FMaterialAttributeDefinitions::GetID(MP_Anisotropy) };
	CHECK(Gather(Convert).GetPropertyConnected() == 0);
	Set->Inputs[1].Connect(0, AddExpression<UMaterialExpressionConstant>(*Material));
	CHECK(Gather(Convert).GetPropertyConnected() == Connected(MP_Anisotropy));

	// The material reads these from its other inputs, not from the front material.
	Set->AttributeSetTypes = { FMaterialAttributeDefinitions::GetID(MP_OpacityMask) };
	CHECK(Gather(Convert).GetPropertyConnected() == 0);

	for (const FLegacyShadingModel& ShadingModel : LegacyShadingModels)
	{
		INFO((int32)ShadingModel.Selected);
		Convert->ShadingModelOverride = ShadingModel.Selected;
		CHECK(Gather(Convert).GetShadingModelField() == Models({ ShadingModel.Gathered }));
	}

	// The shading model comes from the graph when the attributes set it, and when the node asks for it.
	Set->AttributeSetTypes = { FMaterialAttributeDefinitions::GetID(MP_ShadingModel) };
	const FSubstrateMaterialInfo FromAttribute = Gather(Convert);
	CHECK(FromAttribute.GetShadingModelField() == 0);
	CHECK(FromAttribute.HasShadingModelFromExpression());
	CHECK(FromAttribute.GetPropertyConnected() == Connected(MP_ShadingModel));

	Set->AttributeSetTypes = { FMaterialAttributeDefinitions::GetID(MP_OpacityMask) };
	Convert->ShadingModelOverride = MSM_FromMaterialExpression;
	const FSubstrateMaterialInfo FromSelection = Gather(Convert);
	CHECK(FromSelection.GetShadingModelField() == 0);
	CHECK(FromSelection.HasShadingModelFromExpression());
	CHECK(FromSelection.GetPropertyConnected() == Connected(MP_ShadingModel));

	// A node in a material function has no material.
	Convert->Material = nullptr;
	Convert->ShadingModelOverride = MSM_Cloth;
	const TStrongObjectPtr<USubsurfaceProfile> Profile(NewObject<USubsurfaceProfile>());
	Convert->SubsurfaceProfile = Profile.Get();
	const FSubstrateMaterialInfo InFunction = Gather(Convert);
	CHECK(InFunction.GetPropertyConnected() == 0);
	CHECK(InFunction.GetShadingModelField() == Models({ SSM_Cloth }));
	CHECK(InFunction.GetSubsurfaceProfile(0) == Profile.Get());
}

// Catches: a slab with subsurface scattering classified as another kind, which picks another shader path and may skip the
// subsurface post process, and a slab or eye whose profile the material does not register with the renderer.
TEST_CASE("MaterialBuild::SubstrateMaterialInfo::Subsurface and specular profiles are collected", "[MaterialBuild][SubstrateMaterialInfo]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	const TStrongObjectPtr<USubsurfaceProfile> Subsurface(NewObject<USubsurfaceProfile>());
	const TStrongObjectPtr<USpecularProfile> Specular(NewObject<USpecularProfile>());
	UMaterialExpressionSubstrateSlabBSDF* Slab = AddExpression<UMaterialExpressionSubstrateSlabBSDF>(*Material);

	// The type only counts once the slab has a mean free path.
	Slab->SubSurfaceType = MSS_Wrap;
	CHECK(Gather(Slab).GetShadingModelField() == Models({ SSM_DefaultLit }));

	Slab->SSSMFP.Connect(0, AddExpression<UMaterialExpressionConstant>(*Material));
	CHECK(Gather(Slab).GetShadingModelField() == Models({ SSM_SubsurfaceWrap }));
	Slab->SubSurfaceType = MSS_TwoSidedWrap;
	CHECK(Gather(Slab).GetShadingModelField() == Models({ SSM_SubsurfaceThinTwoSided }));
	Slab->SubSurfaceType = MSS_Diffusion;
	CHECK(Gather(Slab).GetShadingModelField() == Models({ SSM_SubsurfaceMFP }));
	Slab->SubSurfaceType = MSS_SimpleVolume;
	CHECK(Gather(Slab).GetShadingModelField() == Models({ SSM_SubsurfaceMFP }));
	CHECK(Gather(Slab).CountSubsurfaceProfiles() == 0);
	CHECK(Gather(Slab).CountSpecularProfiles() == 0);

	// A profile wins over the type.
	Slab->SubSurfaceType = MSS_Wrap;
	Slab->SubsurfaceProfile = Subsurface.Get();
	Slab->SpecularProfile = Specular.Get();
	const FSubstrateMaterialInfo SlabInfo = Gather(Slab);
	CHECK(SlabInfo.GetShadingModelField() == Models({ SSM_SubsurfaceProfile }));
	REQUIRE(SlabInfo.CountSubsurfaceProfiles() == 1);
	CHECK(SlabInfo.GetSubsurfaceProfile(0) == Subsurface.Get());
	REQUIRE(SlabInfo.CountSpecularProfiles() == 1);
	CHECK(SlabInfo.GetSpecularProfile(0) == Specular.Get());

	UMaterialExpressionSubstrateEyeBSDF* Eye = AddExpression<UMaterialExpressionSubstrateEyeBSDF>(*Material);
	CHECK(Gather(Eye).CountSubsurfaceProfiles() == 0);
	Eye->SubsurfaceProfile = Subsurface.Get();
	const FSubstrateMaterialInfo EyeInfo = Gather(Eye);
	CHECK(EyeInfo.GetShadingModelField() == Models({ SSM_Eye }));
	REQUIRE(EyeInfo.CountSubsurfaceProfiles() == 1);
	CHECK(EyeInfo.GetSubsurfaceProfile(0) == Subsurface.Get());
}

// Catches: a toon profile the graph can select missing from the material, or listed under another parameter, so that the toon
// BSDF shades with the default profile.
TEST_CASE("MaterialBuild::SubstrateMaterialInfo::Toon profiles are collected through the nodes that select them", "[MaterialBuild][SubstrateMaterialInfo]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	const TStrongObjectPtr<UToonProfile> Profiles[] = { TStrongObjectPtr<UToonProfile>(NewObject<UToonProfile>()), TStrongObjectPtr<UToonProfile>(NewObject<UToonProfile>()) };

	UMaterialExpressionSubstrateToonProfileParameter* First = AddExpression<UMaterialExpressionSubstrateToonProfileParameter>(*Material);
	First->ToonProfile = Profiles[0].Get();
	First->ParameterName = TEXT("First");
	UMaterialExpressionSubstrateToonProfileParameter* Second = AddExpression<UMaterialExpressionSubstrateToonProfileParameter>(*Material);
	Second->ToonProfile = Profiles[1].Get();
	Second->ParameterName = TEXT("Second");

	UMaterialExpressionSubstrateSelectToonProfile* Select = AddExpression<UMaterialExpressionSubstrateSelectToonProfile>(*Material);
	Select->A.Connect(0, First);
	Select->B.Connect(0, Second);
	UMaterialExpressionSubstrateToonBSDF* Toon = AddExpression<UMaterialExpressionSubstrateToonBSDF>(*Material);
	CHECK(Gather(Toon).CountToonProfiles() == 0);
	Toon->ToonProfile.Connect(0, Select);

	const FSubstrateMaterialInfo Info = Gather(Toon);
	CHECK(Info.GetShadingModelField() == Models({ SSM_Toon }));
	REQUIRE(Info.CountToonProfiles() == 2);
	CHECK(Info.GetToonProfile(0)->ToonProfile == Profiles[0].Get());
	CHECK(Info.GetToonProfile(0)->ParameterName == TEXT("First"));
	CHECK(Info.GetToonProfile(1)->ToonProfile == Profiles[1].Get());
	CHECK(Info.GetToonProfile(1)->ParameterName == TEXT("Second"));

	First->ToonProfile = nullptr;
	REQUIRE(Gather(Toon).CountToonProfiles() == 1);
	CHECK(Gather(Toon).GetToonProfile(0)->ParameterName == TEXT("Second"));
}

// Catches: a material that combines BSDFs losing the shading model of one of them, a decal not classified as a decal, and the
// material editor not finding the nodes of a function when it draws their Substrate information.
TEST_CASE("MaterialBuild::SubstrateMaterialInfo::Operators gather all their inputs", "[MaterialBuild][SubstrateMaterialInfo]")
{
	UClass* const SourceClasses[] = { UMaterialExpressionSubstrateUnlitBSDF::StaticClass(), UMaterialExpressionSubstrateHairBSDF::StaticClass() };
	const uint32 SourceModels[] = { Models({ SSM_Unlit }), Models({ SSM_Hair }) };
	for (const FOperatorClass& OperatorClass : GetOperatorClasses())
	{
		INFO(OperatorClass.Class->GetName());
		const TStrongObjectPtr<UMaterial> Material = NewMaterial();
		UMaterialExpression* Operator = AddExpressionOfClass(*Material, OperatorClass.Class);

		// Unconnected while the user builds the graph.
		FSubstrateMaterialInfo Info = Gather(Operator);
		CHECK(Info.GetShadingModelField() == OperatorClass.OwnModels);
		CHECK((Info.GetGuids() == TArray<FGuid>{ Operator->MaterialExpressionGuid }));

		TArray<FGuid> ExpectedGuids;
		uint32 ExpectedModels = OperatorClass.OwnModels;
		for (int32 Index = 0; Index < OperatorClass.Pins.Num(); ++Index)
		{
			UMaterialExpression* Source = AddExpressionOfClass(*Material, SourceClasses[Index]);
			ConnectPin(Operator, OperatorClass.Pins[Index], Source);
			ExpectedGuids.Add(Source->MaterialExpressionGuid);
			ExpectedModels |= SourceModels[Index];
		}
		ExpectedGuids.Add(Operator->MaterialExpressionGuid);

		Info = Gather(Operator);
		CHECK(Info.GetShadingModelField() == ExpectedModels);
		CHECK((Info.GetGuids() == ExpectedGuids));
		CHECK_FALSE(Info.GetSubstrateTreeOutOfStackDepthOccurred());

		// The GUIDs are only collected on request.
		FSubstrateMaterialInfo WithoutGuids;
		Operator->GatherSubstrateMaterialInfo(WithoutGuids, 0);
		CHECK(WithoutGuids.GetShadingModelField() == ExpectedModels);
		CHECK(WithoutGuids.GetGuids().IsEmpty());
	}
}

// Catches: the editor hanging or crashing on a graph with a loop, and a wide but shallow graph rejected as too deep because a
// node does not leave the depth it entered.
TEST_CASE("MaterialBuild::SubstrateMaterialInfo::Each operator stops at a loop and counts only depth", "[MaterialBuild][SubstrateMaterialInfo]")
{
	for (const FOperatorClass& OperatorClass : GetOperatorClasses())
	{
		INFO(OperatorClass.Class->GetName());
		const TStrongObjectPtr<UMaterial> Material = NewMaterial();
		UMaterialExpression* Operator = AddExpressionOfClass(*Material, OperatorClass.Class);

		FSubstrateMaterialInfo Siblings;
		for (int32 Index = 0; Index <= SUBSTRATE_TREE_MAX_DEPTH; ++Index)
		{
			Operator->GatherSubstrateMaterialInfo(Siblings, 0);
		}
		CHECK_FALSE(Siblings.GetSubstrateTreeOutOfStackDepthOccurred());

		ConnectPin(Operator, OperatorClass.Pins[0], Operator);
		FSubstrateMaterialInfo Loop = Gather(Operator);
		CHECK(Loop.GetSubstrateTreeOutOfStackDepthOccurred());
	}

	// The deepest tree that is allowed still reaches its BSDF, one level more does not.
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpression* Top = AddExpression<UMaterialExpressionSubstrateUnlitBSDF>(*Material);
	for (int32 Depth = 0; Depth < SUBSTRATE_TREE_MAX_DEPTH; ++Depth)
	{
		UMaterialExpressionSubstrateWeight* Weight = AddExpression<UMaterialExpressionSubstrateWeight>(*Material);
		Weight->A.Connect(0, Top);
		Top = Weight;
	}
	FSubstrateMaterialInfo Deepest = Gather(Top);
	CHECK(Deepest.GetShadingModelField() == Models({ SSM_Unlit }));
	CHECK_FALSE(Deepest.GetSubstrateTreeOutOfStackDepthOccurred());

	UMaterialExpressionSubstrateWeight* OneMore = AddExpression<UMaterialExpressionSubstrateWeight>(*Material);
	OneMore->A.Connect(0, Top);
	FSubstrateMaterialInfo TooDeep = Gather(OneMore);
	CHECK(TooDeep.GetShadingModelField() == 0);
	CHECK(TooDeep.GetSubstrateTreeOutOfStackDepthOccurred());
}

// Catches: a branch of a switch left out. Which one a platform or instance takes is not known yet, so the material must allow for
// the shading models of all of them.
TEST_CASE("MaterialBuild::SubstrateMaterialInfo::Switches gather every branch", "[MaterialBuild][SubstrateMaterialInfo]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpression* Unlit = AddExpression<UMaterialExpressionSubstrateUnlitBSDF>(*Material);
	UMaterialExpression* Hair = AddExpression<UMaterialExpressionSubstrateHairBSDF>(*Material);

	// Gathers with each input connected alone, then with the first two connected.
	auto CheckInputs = [Unlit, Hair](UMaterialExpression* Switch, TConstArrayView<FExpressionInput*> Inputs)
	{
		INFO(Switch->GetClass()->GetName());
		CHECK(Gather(Switch).GetShadingModelField() == 0);
		for (FExpressionInput* Input : Inputs)
		{
			Input->Connect(0, Hair);
			CHECK(Gather(Switch).GetShadingModelField() == Models({ SSM_Hair }));
			*Input = FExpressionInput();
		}
		Inputs[0]->Connect(0, Unlit);
		Inputs[1]->Connect(0, Hair);
		CHECK(Gather(Switch).GetShadingModelField() == Models({ SSM_Unlit, SSM_Hair }));
	};

	UMaterialExpressionStaticSwitch* StaticSwitch = AddExpression<UMaterialExpressionStaticSwitch>(*Material);
	CheckInputs(StaticSwitch, { &StaticSwitch->A, &StaticSwitch->B });

	UMaterialExpressionStaticSwitchParameter* SwitchParameter = AddExpression<UMaterialExpressionStaticSwitchParameter>(*Material);
	CheckInputs(SwitchParameter, { &SwitchParameter->A, &SwitchParameter->B });

	UMaterialExpressionQualitySwitch* QualitySwitch = AddExpression<UMaterialExpressionQualitySwitch>(*Material);
	TArray<FExpressionInput*> QualityInputs = { &QualitySwitch->Default };
	for (FExpressionInput& Input : QualitySwitch->Inputs)
	{
		QualityInputs.Add(&Input);
	}
	CheckInputs(QualitySwitch, QualityInputs);

	UMaterialExpressionShadingPathSwitch* ShadingPathSwitch = AddExpression<UMaterialExpressionShadingPathSwitch>(*Material);
	TArray<FExpressionInput*> ShadingPathInputs = { &ShadingPathSwitch->Default };
	for (FExpressionInput& Input : ShadingPathSwitch->Inputs)
	{
		ShadingPathInputs.Add(&Input);
	}
	CheckInputs(ShadingPathSwitch, ShadingPathInputs);
}

// Catches: a function call that gathers another output than the connected one, a function that shades with its preview instead of
// what the caller connects, and a function still linked to a caller after the gather, which changes other materials that call it.
TEST_CASE("MaterialBuild::SubstrateMaterialInfo::Function calls gather the connected output with the caller's inputs", "[MaterialBuild][SubstrateMaterialInfo]")
{
	const TStrongObjectPtr<UMaterialFunction> Function = NewFunction(TEXT("MF_SubstrateMaterialInfo"));
	UMaterialExpressionFunctionInput* In = AddExpression<UMaterialExpressionFunctionInput>(*Function);
	In->InputName = TEXT("In");
	In->InputType = FunctionInput_Substrate;
	In->ConditionallyGenerateId(true);
	UMaterialExpressionFunctionOutput* PassThrough = AddExpression<UMaterialExpressionFunctionOutput>(*Function);
	PassThrough->OutputName = TEXT("PassThrough");
	PassThrough->SortPriority = 0;
	PassThrough->A.Connect(0, In);
	PassThrough->ConditionallyGenerateId(true);
	UMaterialExpressionFunctionOutput* Hair = AddExpression<UMaterialExpressionFunctionOutput>(*Function);
	Hair->OutputName = TEXT("Hair");
	Hair->SortPriority = 1;
	Hair->A.Connect(0, AddExpression<UMaterialExpressionSubstrateHairBSDF>(*Function));
	Hair->ConditionallyGenerateId(true);
	UMaterialExpressionSubstrateAdd* Add = AddExpression<UMaterialExpressionSubstrateAdd>(*Function);
	Add->A.Connect(0, In);
	Add->B.Connect(0, In);
	UMaterialExpressionFunctionOutput* ReadTwice = AddExpression<UMaterialExpressionFunctionOutput>(*Function);
	ReadTwice->OutputName = TEXT("ReadTwice");
	ReadTwice->SortPriority = 2;
	ReadTwice->A.Connect(0, Add);
	ReadTwice->ConditionallyGenerateId(true);
	In->Preview.Connect(0, AddExpression<UMaterialExpressionSubstrateToonBSDF>(*Function));
	In->bUsePreviewValueAsDefault = true;

	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionMaterialFunctionCall* Inner = AddExpression<UMaterialExpressionMaterialFunctionCall>(*Material);
	CHECK(Gather(Inner).GetShadingModelField() == 0);
	REQUIRE(Inner->SetMaterialFunction(Function.Get()));
	REQUIRE(Inner->FunctionInputs.Num() == 1);
	REQUIRE(Inner->FunctionOutputs.Num() == 3);
	UMaterialExpression* Unlit = AddExpression<UMaterialExpressionSubstrateUnlitBSDF>(*Material);
	Inner->FunctionInputs[0].Input.Connect(0, Unlit);

	CHECK(Gather(Inner, 0).GetShadingModelField() == Models({ SSM_Unlit }));
	CHECK(Gather(Inner, 1).GetShadingModelField() == Models({ SSM_Hair }));
	// The second read also gets the caller's input, not the preview.
	const FSubstrateMaterialInfo Twice = Gather(Inner, 2);
	CHECK(Twice.GetShadingModelField() == Models({ SSM_Unlit }));
	CHECK((Twice.GetGuids() == TArray<FGuid>{ Unlit->MaterialExpressionGuid, Unlit->MaterialExpressionGuid, Add->MaterialExpressionGuid }));
	CHECK(Gather(Inner, 3).GetShadingModelField() == 0);
	CHECK(Gather(Inner, INDEX_NONE).GetShadingModelField() == 0);

	// A node passes on which output it is connected to.
	UMaterialExpressionStaticSwitch* Switch = AddExpression<UMaterialExpressionStaticSwitch>(*Material);
	Switch->A.Connect(1, Inner);
	CHECK(Gather(Switch).GetShadingModelField() == Models({ SSM_Hair }));
	UMaterialExpressionSubstrateWeight* Weight = AddExpression<UMaterialExpressionSubstrateWeight>(*Material);
	Weight->A.Connect(1, Inner);
	CHECK(Gather(Weight).GetShadingModelField() == Models({ SSM_Hair }));

	// A call whose input is another call to the same function. The input belongs to both, and must not read itself.
	UMaterialExpressionMaterialFunctionCall* Outer = AddExpression<UMaterialExpressionMaterialFunctionCall>(*Material);
	REQUIRE(Outer->SetMaterialFunction(Function.Get()));
	Outer->FunctionInputs[0].Input.Connect(0, Inner);
	CHECK(Gather(Outer, 0).GetShadingModelField() == Models({ SSM_Unlit }));

	// Without a caller the input is its preview again.
	CHECK(Gather(In).GetShadingModelField() == Models({ SSM_Toon }));
}

// Catches: a function input that gathers nothing when the caller leaves it unconnected. It compiles as a default slab, so the
// material must be default lit.
TEST_CASE("MaterialBuild::SubstrateMaterialInfo::An unconnected function input is the default slab", "[MaterialBuild][SubstrateMaterialInfo]")
{
	const TStrongObjectPtr<UMaterialFunction> Function = NewFunction(TEXT("MF_SubstrateMaterialInfoPreview"));
	UMaterialExpressionFunctionInput* In = AddExpression<UMaterialExpressionFunctionInput>(*Function);
	In->InputType = FunctionInput_Substrate;
	In->MaterialExpressionGuid = FGuid::NewGuid();
	In->bUsePreviewValueAsDefault = true;

	const FSubstrateMaterialInfo WithoutPreview = Gather(In);
	CHECK(WithoutPreview.GetShadingModelField() == Models({ SSM_DefaultLit }));
	CHECK((WithoutPreview.GetGuids() == TArray<FGuid>{ In->MaterialExpressionGuid }));

	// The preview only stands in for the caller's input when the function says so.
	In->Preview.Connect(0, AddExpression<UMaterialExpressionSubstrateHairBSDF>(*Function));
	CHECK(Gather(In).GetShadingModelField() == Models({ SSM_Hair }));
	In->bUsePreviewValueAsDefault = false;
	CHECK(Gather(In).GetShadingModelField() == Models({ SSM_DefaultLit }));

	// Nor does it for an input that is not Substrate.
	In->bUsePreviewValueAsDefault = true;
	In->InputType = FunctionInput_Scalar;
	CHECK(Gather(In).GetShadingModelField() == Models({ SSM_DefaultLit }));
}

} // namespace UE::MaterialBuild::Tests::Translation

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR
