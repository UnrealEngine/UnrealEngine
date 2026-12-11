// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The material cook, in the cooker process without Engine. One scenario follows a material from its graph to a cooked
// package. Each section covers a part of the cook that runs without Engine; the expression graph, the cached expression
// data, translation, the material shader compile and the cooked package join it as they move below Engine.

#if WITH_LOW_LEVEL_TESTS && WITH_EDITOR

#include "MaterialCookFixture.h"
#include "Materials/IMaterialCookHost.h"
#include "Materials/Material.h"
#include "Materials/MaterialDefaultPaths.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MaterialShared.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TestHarness.h"
#include "UObject/Package.h"

namespace UE::Cook::Tests
{

TEST_CASE("RenderCooker::MaterialCook::A material goes from graph to cooked package", "[RenderCooker][Materials]")
{
	FMaterialCookFixture Fixture;

	// The cooker of a layer 1 game names no default material, so a new material loads none: a default would need /Engine
	// content and Engine to load it.
	for (int32 Domain = 0; Domain < MD_MAX; ++Domain)
	{
		CHECK(UE::Materials::ResolveDefaultMaterialPath(EMaterialDomain(Domain)).IsEmpty());
	}

	UPackage* Package = Fixture.NewPackage(TEXT("M_Test"));
	UMaterial* Material = Fixture.NewAsset<UMaterial>(*Package, TEXT("M_Test"));
	REQUIRE(Material);

	SECTION("A runtime instance of the material overrides its parameters")
	{
		UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(Material, Package);
		REQUIRE(Instance);
		CHECK(Instance->Parent == Material);

		Instance->SetScalarParameterValue(TEXT("Brightness"), 2.0f);
		Instance->SetVectorParameterValue(TEXT("Tint"), FLinearColor::Red);
		REQUIRE(Instance->ScalarParameterValues.Num() == 1);
		CHECK(Instance->ScalarParameterValues[0].ParameterInfo.Name == TEXT("Brightness"));
		CHECK(Instance->ScalarParameterValues[0].ParameterValue == 2.0f);
		REQUIRE(Instance->VectorParameterValues.Num() == 1);
		CHECK(Instance->VectorParameterValues[0].ParameterInfo.Name == TEXT("Tint"));
		CHECK(Instance->VectorParameterValues[0].ParameterValue == FLinearColor::Red);
	}

	SECTION("The cook host serves a material that has no cooked resources")
	{
		UE::Materials::IMaterialCookHost& Host = UE::Materials::GetMaterialCookHost();

		TArray<const FMaterialResource*, TInlineAllocator<4>> Resources;
		Host.GetCookedCacheMaterialResources(*Material, Resources);
		CHECK(Resources.IsEmpty());
		CHECK_FALSE(Host.Material_IsCachedCookedPlatformDataLoaded(*Material, nullptr));

		// The inline shader maps of a cook: only their count, zero, is written, and reading it back loads none.
		TArray<uint8> Bytes;
		TArray<FMaterialResource> Loaded;
		FMemoryWriter Writer(Bytes);
		Host.SerializeInlineShaderMapsForCook(*Material, Writer, Loaded);
		CHECK(Bytes.Num() == sizeof(int32));

		FMemoryReader Reader(Bytes);
		Host.SerializeInlineShaderMapsForCook(*Material, Reader, Loaded);
		CHECK(Loaded.IsEmpty());
		CHECK(Reader.Tell() == Bytes.Num());

		Host.Material_ClearAllCachedCookedPlatformData(*Material);
	}

	SECTION("A material function saves and loads as an empty graph")
	{
		// Only Engine reads expressions so far, so the function has none, and its own properties make the round trip.
		UPackage* FunctionPackage = Fixture.NewPackage(TEXT("MF_Test"));
		UMaterialFunction* Function = Fixture.NewAsset<UMaterialFunction>(*FunctionPackage, TEXT("MF_Test"));
		Function->UserExposedCaption = TEXT("Cube shade");
		Function->bExposeToLibrary = true;
		Function->LibraryCategoriesText = { FText::FromString(TEXT("Layer1")) };

		UMaterialFunction* Loaded = Fixture.SaveAndReload<UMaterialFunction>(*FunctionPackage, TEXT("MF_Test"));
		REQUIRE(Loaded);
		CHECK(Loaded->GetUserExposedCaption() == TEXT("Cube shade"));
		CHECK(Loaded->bExposeToLibrary);
		REQUIRE(Loaded->LibraryCategoriesText.Num() == 1);
		CHECK(Loaded->LibraryCategoriesText[0].ToString() == TEXT("Layer1"));
		CHECK(Loaded->GetExpressions().IsEmpty());
		CHECK(Loaded->GetBaseFunction() == Loaded);
	}
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITOR
