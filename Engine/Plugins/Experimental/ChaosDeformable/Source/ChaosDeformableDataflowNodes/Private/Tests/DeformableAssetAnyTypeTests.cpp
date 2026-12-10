// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DataflowNodes/DeformableAssetAnyType.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosFlesh/FleshAsset.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/Package.h"

// Get/GetArray check() on an array/single mismatch, so only the type mismatch paths are tested here
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetAnyTypeGetTest, "ChaosDeformable.Dataflow.DeformableAssetAnyType.GetTypeMismatch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetAnyTypeGetTest::RunTest(const FString& Parameters)
{
	UChaosClothAsset* const ClothAsset = NewObject<UChaosClothAsset>(GetTransientPackage(), NAME_None, RF_Transient);
	UFleshAsset* const FleshAsset = NewObject<UFleshAsset>(GetTransientPackage(), NAME_None, RF_Transient);

	const FDeformableSupportedAssetOrArrayType Default;
	TestFalse(TEXT("Default is not an array"), Default.IsArray());
	TestNull(TEXT("Default holds a null cloth asset"), Default.Get<UChaosClothAssetBase>().Get());

	const FDeformableSupportedAssetOrArrayType Cloth{ TObjectPtr<UChaosClothAsset>(ClothAsset) };
	TestFalse(TEXT("Single cloth is not an array"), Cloth.IsArray());
	TestTrue(TEXT("Single cloth Get<UChaosClothAssetBase>"), Cloth.Get<UChaosClothAssetBase>().Get() == ClothAsset);
	TestNull(TEXT("Single cloth Get<UFleshAsset> is null"), Cloth.Get<UFleshAsset>().Get());
	TestNull(TEXT("Single cloth Get<UDeformableAsset> is null"), Cloth.Get<UDeformableAsset>().Get());

	const FDeformableSupportedAssetOrArrayType Flesh{ TObjectPtr<UFleshAsset>(FleshAsset) };
	TestTrue(TEXT("Single flesh Get<UFleshAsset>"), Flesh.Get<UFleshAsset>().Get() == FleshAsset);
	TestNull(TEXT("Single flesh Get<UChaosClothAssetBase> is null"), Flesh.Get<UChaosClothAssetBase>().Get());

	const TArray<TObjectPtr<UFleshAsset>> FleshArray = { FleshAsset, FleshAsset };
	const FDeformableSupportedAssetOrArrayType FleshArrayValue(FleshArray);
	TestTrue(TEXT("Flesh array is an array"), FleshArrayValue.IsArray());
	TestEqual(TEXT("Flesh array GetArray<UFleshAsset>"), FleshArrayValue.GetArray<UFleshAsset>().Num(), 2);
	TestEqual(TEXT("Flesh array GetArray<UChaosClothAssetBase> is empty"), FleshArrayValue.GetArray<UChaosClothAssetBase>().Num(), 0);
	TestEqual(TEXT("Flesh array GetArray<UDeformableAsset> is empty"), FleshArrayValue.GetArray<UDeformableAsset>().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetAnyTypeSerializeTest, "ChaosDeformable.Dataflow.DeformableAssetAnyType.SerializeRoundTrip", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetAnyTypeSerializeTest::RunTest(const FString& Parameters)
{
	UChaosClothAsset* const ClothAsset = NewObject<UChaosClothAsset>(GetTransientPackage(), NAME_None, RF_Transient);
	UDeformableAsset* const DeformableAsset = NewObject<UDeformableAsset>(GetTransientPackage(), NAME_None, RF_Transient);

	// Single asset
	{
		FDeformableSupportedAssetOrArrayType Source{ TObjectPtr<UChaosClothAsset>(ClothAsset) };
		TArray<uint8> Bytes;
		FObjectWriter Writer(Bytes);
		Source.Serialize(Writer);

		FDeformableSupportedAssetOrArrayType Loaded{ TObjectPtr<UDeformableAsset>(DeformableAsset) };
		FObjectReader Reader(Bytes);
		Loaded.Serialize(Reader);
		TestFalse(TEXT("Single round trip is not an array"), Loaded.IsArray());
		TestTrue(TEXT("Single round trip keeps the cloth asset"), Loaded.Get<UChaosClothAssetBase>().Get() == ClothAsset);
		TestNull(TEXT("Single round trip replaces the previous alternative"), Loaded.Get<UDeformableAsset>().Get());
	}

	// Array
	{
		const TArray<TObjectPtr<UDeformableAsset>> Array = { DeformableAsset, nullptr };
		FDeformableSupportedAssetOrArrayType Source(Array);
		TArray<uint8> Bytes;
		FObjectWriter Writer(Bytes);
		Source.Serialize(Writer);

		FDeformableSupportedAssetOrArrayType Loaded;
		FObjectReader Reader(Bytes);
		Loaded.Serialize(Reader);
		TestTrue(TEXT("Array round trip is an array"), Loaded.IsArray());
		const TArray<TObjectPtr<UDeformableAsset>>& LoadedArray = Loaded.GetArray<UDeformableAsset>();
		if (TestEqual(TEXT("Array round trip keeps the element count"), LoadedArray.Num(), 2))
		{
			TestTrue(TEXT("Array round trip keeps element 0"), LoadedArray[0].Get() == DeformableAsset);
			TestNull(TEXT("Array round trip keeps the null element"), LoadedArray[1].Get());
		}
	}
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
