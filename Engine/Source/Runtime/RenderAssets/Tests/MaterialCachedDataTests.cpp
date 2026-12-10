// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "MaterialCachedData.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameters.h"
#include "TestHarness.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::RenderAssets::Tests
{

// Parameter defaults as the material build caches them, read back through the lookups that take the owning material, the
// owner-free lookups other modules use, and a material instance's inheritance chain.
TEST_CASE("RenderAssets::MaterialCachedData::ParameterLookups", "[RenderAssets][MaterialCachedData]")
{
	TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
	REQUIRE(Material);

	const FMaterialParameterInfo Roughness(FName(TEXT("Roughness")));
	const FMaterialParameterInfo Glow(FName(TEXT("Glow")));
	const FMaterialParameterInfo Tint(FName(TEXT("Tint")));
	const FMaterialParameterInfo Label(FName(TEXT("Label")));
	const FMaterialParameterInfo Missing(FName(TEXT("Missing")));

	FMaterialCachedExpressionData Data;
	Data.RuntimeEntries[(int32)EMaterialParameterType::Scalar].ParameterInfoSet.Add(Roughness);
	Data.ScalarValues.Add(0.25f);
	Data.ScalarPrimitiveDataIndexValues.Add(INDEX_NONE);
	Data.RuntimeEntries[(int32)EMaterialParameterType::Scalar].ParameterInfoSet.Add(Glow);
	Data.ScalarValues.Add(4.0f);
	Data.ScalarPrimitiveDataIndexValues.Add(2);
	Data.RuntimeEntries[(int32)EMaterialParameterType::Vector].ParameterInfoSet.Add(Tint);
	Data.VectorValues.Add(FLinearColor(0.1f, 0.2f, 0.3f, 1.0f));
	Data.VectorPrimitiveDataIndexValues.Add(INDEX_NONE);
	// A font parameter whose default names no font; only the page is set.
	Data.RuntimeEntries[(int32)EMaterialParameterType::Font].ParameterInfoSet.Add(Label);
	Data.FontValues.AddDefaulted();
	Data.FontPageValues.Add(3);

	// Values and properties, looked up by name.
	FMaterialParameterMetadata GlowResult;
	REQUIRE(Data.GetParameterValue(EMaterialParameterType::Scalar, FMemoryImageMaterialParameterInfo(Glow), GlowResult, *Material));
	CHECK(GlowResult.Value.AsScalar() == 4.0f);
	CHECK(GlowResult.PrimitiveDataIndex == 2);

	FMaterialParameterMetadata TintResult;
	REQUIRE(Data.GetParameterValue(EMaterialParameterType::Vector, FMemoryImageMaterialParameterInfo(Tint), TintResult, *Material));
	CHECK(TintResult.Value.AsLinearColor() == FLinearColor(0.1f, 0.2f, 0.3f, 1.0f));

	FMaterialParameterMetadata MissingResult;
	CHECK_FALSE(Data.GetParameterValue(EMaterialParameterType::Scalar, FMemoryImageMaterialParameterInfo(Missing), MissingResult, *Material));
	CHECK_FALSE(Data.GetParameterValue(EMaterialParameterType::Vector, FMemoryImageMaterialParameterInfo(Glow), MissingResult, *Material));
	CHECK(MissingResult.Value.Type == EMaterialParameterType::None);

	// Without a font the value has no font and no page texture, but keeps its page.
	FMaterialParameterMetadata LabelResult;
	REQUIRE(Data.GetParameterValue(EMaterialParameterType::Font, FMemoryImageMaterialParameterInfo(Label), LabelResult, *Material));
	CHECK(LabelResult.Value.Type == EMaterialParameterType::Font);
	CHECK(LabelResult.Value.Font.Value == nullptr);
	CHECK(LabelResult.Value.Font.Page == 3);
	CHECK(LabelResult.Value.AsTextureObject() == nullptr);

	FMaterialParameterMetadata RoughnessResult;
	REQUIRE(Data.GetParameterValue(EMaterialParameterType::Scalar, FMemoryImageMaterialParameterInfo(Roughness), RoughnessResult, *Material));
	CHECK(RoughnessResult.Value.AsScalar() == 0.25f);
	CHECK(RoughnessResult.PrimitiveDataIndex == INDEX_NONE);

	// The owner-free lookups: the index reaches the value arrays directly, and the properties pass leaves the value unset.
	const int32 GlowIndex = Data.FindParameterIndex(EMaterialParameterType::Scalar, FMemoryImageMaterialParameterInfo(Glow));
	REQUIRE(GlowIndex != INDEX_NONE);
	CHECK(Data.ScalarValues[GlowIndex] == 4.0f);
	FMaterialParameterMetadata GlowProperties;
	Data.FillParameterPropertiesByIndex(EMaterialParameterType::Scalar, GlowIndex, GlowProperties);
	CHECK(GlowProperties.PrimitiveDataIndex == 2);
	CHECK(GlowProperties.Value.Type == EMaterialParameterType::None);
	CHECK(Data.FindParameterIndex(EMaterialParameterType::Scalar, FMemoryImageMaterialParameterInfo(Missing)) == INDEX_NONE);

	// A material owns the data its chain names, even when it has none of its own yet.
	FMaterialInheritanceChain MaterialChain;
	Material->GetMaterialInheritanceChain(MaterialChain);
	CHECK(MaterialChain.GetBaseMaterial() == Material.Get());
	CHECK(&MaterialChain.GetCachedExpressionDataOwner() == Material.Get());
	CHECK(MaterialChain.MaterialInstances.IsEmpty());

	// An instance without data of its own reads its parent's data, so the parent is the owner.
	TStrongObjectPtr<UMaterialInstanceDynamic> Instance(UMaterialInstanceDynamic::Create(Material.Get(), GetTransientPackage()));
	REQUIRE(Instance);
	FMaterialInheritanceChain InstanceChain;
	Instance->GetMaterialInheritanceChain(InstanceChain);
	CHECK(InstanceChain.GetBaseMaterial() == Material.Get());
	CHECK(&InstanceChain.GetCachedExpressionDataOwner() == Material.Get());
	CHECK(&InstanceChain.GetCachedExpressionData() == &Material->GetCachedExpressionData());
	REQUIRE(InstanceChain.MaterialInstances.Num() == 1);
	CHECK(InstanceChain.MaterialInstances[0] == Instance.Get());

	// The instance's own override answers by name through the chain.
	Instance->SetScalarParameterValue(Glow.Name, 7.0f);
	FMaterialParameterMetadata Override;
	REQUIRE(Instance->GetParameterValue(EMaterialParameterType::Scalar, FMemoryImageMaterialParameterInfo(Glow), Override));
	CHECK(Override.Value.AsScalar() == 7.0f);
	CHECK_FALSE(Instance->GetParameterValue(EMaterialParameterType::Scalar, FMemoryImageMaterialParameterInfo(Missing), Override));

	// The list of all scalars holds only parameters the material declares, so an override of an undeclared one is left out.
	TMap<FMaterialParameterInfo, FMaterialParameterMetadata> InstanceScalars;
	Instance->GetAllParametersOfType(EMaterialParameterType::Scalar, InstanceScalars);
	CHECK(InstanceScalars.IsEmpty());

	// The parent material has no parameters of its own.
	TMap<FMaterialParameterInfo, FMaterialParameterMetadata> MaterialScalars;
	Material->GetAllParametersOfType(EMaterialParameterType::Scalar, MaterialScalars);
	CHECK(MaterialScalars.IsEmpty());
}

} // namespace UE::RenderAssets::Tests

#endif // WITH_LOW_LEVEL_TESTS
