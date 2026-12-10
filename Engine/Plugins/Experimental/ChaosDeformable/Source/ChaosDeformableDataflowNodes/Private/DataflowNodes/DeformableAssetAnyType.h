// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "Dataflow/DataflowAnyType.h"
#include "Dataflow/DataflowTypePolicy.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosOutfitAsset/OutfitAsset.h"
#include "ChaosFlesh/FleshAsset.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "Concepts/DerivedFrom.h"
#include "Misc/TVariant.h"

#include "DeformableAssetAnyType.generated.h"

USTRUCT()
struct FDeformableSupportedAssetOrArrayType
{
	GENERATED_BODY()

	TVariant<
		TObjectPtr<UChaosClothAssetBase>,
		TObjectPtr<UFleshAsset>,
		TObjectPtr<UDeformableAsset>,
		TArray<TObjectPtr<UChaosClothAssetBase>>,
		TArray<TObjectPtr<UFleshAsset>>,
		TArray<TObjectPtr<UDeformableAsset>>
	> AssetOrArray;

	FDeformableSupportedAssetOrArrayType() = default;

	template <UE::CDerivedFrom<UChaosClothAssetBase> T>
	FDeformableSupportedAssetOrArrayType(const TObjectPtr<T>& Asset)
		: AssetOrArray(TInPlaceType<TObjectPtr<UChaosClothAssetBase>>(), Asset)
	{}

	FDeformableSupportedAssetOrArrayType(const TObjectPtr<UFleshAsset>& Asset)
		: AssetOrArray(TInPlaceType<TObjectPtr<UFleshAsset>>(), Asset)
	{}

	FDeformableSupportedAssetOrArrayType(const TObjectPtr<UDeformableAsset>& Asset)
		: AssetOrArray(TInPlaceType<TObjectPtr<UDeformableAsset>>(), Asset)
	{}

	template <UE::CDerivedFrom<UChaosClothAssetBase> T>
	FDeformableSupportedAssetOrArrayType(const TArray<TObjectPtr<T>>& Array)
		: AssetOrArray(TInPlaceType<TArray<TObjectPtr<UChaosClothAssetBase>>>(), Array)
	{}

	FDeformableSupportedAssetOrArrayType(const TArray<TObjectPtr<UFleshAsset>>& Array)
		: AssetOrArray(TInPlaceType<TArray<TObjectPtr<UFleshAsset>>>(), Array)
	{}

	FDeformableSupportedAssetOrArrayType(const TArray<TObjectPtr<UDeformableAsset>>& Array)
		: AssetOrArray(TInPlaceType<TArray<TObjectPtr<UDeformableAsset>>>(), Array)
	{}

	bool IsArray() const
	{
		return AssetOrArray.IsType<TArray<TObjectPtr<UChaosClothAssetBase>>>() ||
			AssetOrArray.IsType<TArray<TObjectPtr<UFleshAsset>>>() ||
			AssetOrArray.IsType<TArray<TObjectPtr<UDeformableAsset>>>();
	}

	template <typename T>
	const TObjectPtr<T>& Get() const
	{
		static const TObjectPtr<T> NullPtr = nullptr;
		check(!IsArray());
		if (AssetOrArray.IsType<TObjectPtr<T>>())
		{
			return AssetOrArray.Get<TObjectPtr<T>>();
		}
		else
		{
			return NullPtr;
		}
	}

	template <typename T>
	const TArray<TObjectPtr<T>>& GetArray() const
	{
		static const TArray<TObjectPtr<T>> EmptyArray;
		check(IsArray());
		if (AssetOrArray.IsType<TArray<TObjectPtr<T>>>())
		{
			return AssetOrArray.Get<TArray<TObjectPtr<T>>>();
		}
		else
		{
			return EmptyArray;
		}
	}

	bool Serialize(FArchive& Ar)
	{
		Ar << AssetOrArray;
		return true;
	}
};
template<>
struct TStructOpsTypeTraits<FDeformableSupportedAssetOrArrayType> : public TStructOpsTypeTraitsBase2<FDeformableSupportedAssetOrArrayType>
{
	enum
	{
		WithSerializer = true,
	};
};

UE_DATAFLOW_POLICY_DECLARE_TYPENAME(TObjectPtr<UChaosClothAssetBase>)
UE_DATAFLOW_POLICY_DECLARE_TYPENAME(TObjectPtr<UChaosClothAsset>)
UE_DATAFLOW_POLICY_DECLARE_TYPENAME(TObjectPtr<UChaosOutfitAsset>)
UE_DATAFLOW_POLICY_DECLARE_TYPENAME(TObjectPtr<UFleshAsset>)
UE_DATAFLOW_POLICY_DECLARE_TYPENAME(TObjectPtr<UDeformableAsset>)
UE_DATAFLOW_POLICY_DECLARE_TYPENAME(FDeformableSupportedAssetOrArrayType)

/** Deformable supported asset or array types. */
USTRUCT()
struct FDeformableSupportedAssetOrArrayAnyType : public FDataflowAnyType
{
	GENERATED_BODY()

	struct FAssetOrArrayPolicy :
		public TDataflowMultiTypePolicy<
			TObjectPtr<UChaosClothAssetBase>,
			TObjectPtr<UChaosClothAsset>,
			TObjectPtr<UChaosOutfitAsset>,
			TObjectPtr<UFleshAsset>,
			TObjectPtr<UDeformableAsset>,
			TArray<TObjectPtr<UChaosClothAssetBase>>,
			TArray<TObjectPtr<UChaosClothAsset>>,
			TArray<TObjectPtr<UChaosOutfitAsset>>,
			TArray<TObjectPtr<UFleshAsset>>,
			TArray<TObjectPtr<UDeformableAsset>>>
	{};

	using FPolicyType = FAssetOrArrayPolicy;
	using FStorageType = FDeformableSupportedAssetOrArrayType;

	UPROPERTY(EditAnywhere, Category = Value)
	FDeformableSupportedAssetOrArrayType Value;
};
