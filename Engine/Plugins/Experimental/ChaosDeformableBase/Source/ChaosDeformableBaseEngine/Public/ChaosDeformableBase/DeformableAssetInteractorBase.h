// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ClothingSimulationInteractor.h"
#include "CoreTypes.h"
#include "Math/MathFwd.h"
#include "Templates/Function.h"
#include "DeformableAssetInteractorBase.generated.h"

class UDeformableSKMClothingAssetBase;

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

namespace Chaos::Softs
{
	class FCollectionPropertyConstFacade;
	class FCollectionPropertyFacade;
}

/**
 * Runtime property interactor shared by the deformable asset family (cloth and deformable).
 * Reads and writes the simulation property facades of one simulation model, or of every bound model through one child interactor per model.
 */
UCLASS(Abstract, BlueprintType, MinimalAPI)
class UChaosDeformableAssetInteractorBase : public UClothingInteractor
{
	GENERATED_BODY()
public:

	/** Set properties this interactor references, and the asset properties they were copied from.*/
	UE_API void SetProperties(const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& InCollectionPropertyFacades, const TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>>& InAssetCollectionPropertyFacades);

	UE_DEPRECATED(6.0, "Use SetProperties with the asset collection property facades instead.")
	void SetProperties(const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& InCollectionPropertyFacades)
	{
		SetProperties(InCollectionPropertyFacades, {});
	}

	/** Empty references to all properties.*/
	UE_API void ResetProperties();

	/** Generate a list of the properties held by the primary (first) bound model. Properties for all its LODs will be returned if LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API TArray<FName> GetAllPropertyNames(int32 LODIndex = -1) const;

	// With several bound models, a getter reads the primary (first assigned) model only, and a setter writes every bound model.
	// A property only held by a later model can still be set by name. Facades shared between interactors see writes from either interactor.

	/** Get the value for a property cast to float. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API float GetFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the low value for a weighted property value (same as GetFloatValue). DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API float GetLowFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the high value for a weighted property value. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API float GetHighFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the low and high values for a weighted property value. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API FVector2D GetWeightedFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, FVector2D DefaultValue = FVector2D(0., 0.)) const;

	/** Get the value for a property cast to int. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API int32 GetIntPropertyValue(const FName PropertyName, int32 LODIndex = 0, int32 DefaultValue = 0) const;

	/** Get the value for a property cast to vector. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API FVector GetVectorPropertyValue(const FName PropertyName, int32 LODIndex = 0, FVector DefaultValue = FVector(0.)) const;

	/** Get the string value for a property (typically the associated map name for weighted values). DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API FString GetStringPropertyValue(const FName PropertyName, int32 LODIndex = 0, const FString& DefaultValue = "") const;

	/** Get the value for a property cast to float, as stored in the asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API float GetAssetFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the low value for a weighted property value, as stored in the asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API float GetAssetLowFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the high value for a weighted property value, as stored in the asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API float GetAssetHighFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the low and high values for a weighted property value, as stored in the asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API FVector2D GetAssetWeightedFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, FVector2D DefaultValue = FVector2D(0., 0.)) const;

	/** Get the value for a property cast to int, as stored in the asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API int32 GetAssetIntPropertyValue(const FName PropertyName, int32 LODIndex = 0, int32 DefaultValue = 0) const;

	/** Get the value for a property cast to vector, as stored in the asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API FVector GetAssetVectorPropertyValue(const FName PropertyName, int32 LODIndex = 0, FVector DefaultValue = FVector(0.)) const;

	/** Get the string value for a property (typically the associated map name for weighted values), as stored in the asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API FString GetAssetStringPropertyValue(const FName PropertyName, int32 LODIndex = 0, const FString& DefaultValue = "") const;

	/**Set the value for a property (if it exists). This sets the Low and High values for weighted values. All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API void SetFloatPropertyValue(const FName PropertyName, int32 LODIndex = -1, float Value = 0.f);

	/**Set the low value for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API void SetLowFloatPropertyValue(const FName PropertyName, int32 LODIndex = -1, float Value = 0.f);

	/**Set the high value for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API void SetHighFloatPropertyValue(const FName PropertyName, int32 LODIndex = -1, float Value = 0.f);

	/**Set the low and high values for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API void SetWeightedFloatPropertyValue(const FName PropertyName, int32 LODIndex = -1, FVector2D Value = FVector2D(0., 0.));

	/**Set the value for a property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API void SetIntPropertyValue(const FName PropertyName, int32 LODIndex = -1, int32 Value = 0);

	/**Set the value for a property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API void SetVectorPropertyValue(const FName PropertyName, int32 LODIndex = -1, FVector Value = FVector(0.));

	/**Set the string value for a property (if it exists). This is typically the map name associated with a property. All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API void SetStringPropertyValue(const FName PropertyName, int32 LODIndex = -1, const FString& Value = "");

	/** Reset a property to the value stored in the asset, undoing any value set through this interactor. All LODs are reset when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth Flesh"))
	UE_API void ResetPropertyValue(const FName PropertyName, int32 LODIndex = -1);

protected:
	/** Return the alternative property names resolved for a property name, in priority order. Getters use the first one found, setters write all of them. */
	UE_API virtual const TMap<FName, TArray<FName>>& GetPropertyAliases() const;

	/** One child per bound model when this interactor drives several, otherwise empty and this interactor drives its own model. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UChaosDeformableAssetInteractorBase>> ChildModelInteractors;

private:
	friend class UDeformableSKMClothingSimulationInteractorBase;

	/** Set the Clothing Data this interactor drives when created by a Skeletal Mesh simulation interactor. */
	void SetClothingData(int32 InClothingId, const UDeformableSKMClothingAssetBase* InClothingAsset)
	{
		ClothingId = InClothingId;
		ClothingAsset = InClothingAsset;
	}

	/** Return the first child with properties, or this interactor when there are no children. */
	const UChaosDeformableAssetInteractorBase& GetPrimaryModelInteractor() const;

	/** Return the primary model's property facade at LODIndex, or null when there is none. */
	TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade> GetPropertyFacade(int32 LODIndex) const;

	/**
	 * Return the primary model's asset facade at LODIndex, or null when there is none.
	 * It reads the original asset values, while the property facade holds the runtime values changed by the setters.
	 */
	TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade> GetAssetPropertyFacade(int32 LODIndex) const;

	/** Return the property's key index in the facade, resolving the direct name first and then its aliases in order, or INDEX_NONE. */
	int32 ResolvePropertyKeyIndex(const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, const FName PropertyName) const;

	/** Call SetValue with every alias of the property name, or with the property name itself when it has no aliases. */
	void SetValueWithAliases(const FName PropertyName, const TFunctionRef<void(const FName&)>& SetValue) const;

	/** Visit every bound model's facade at LODIndex, or at every LOD when LODIndex is INDEX_NONE, for the aggregate setters. */
	void ForEachPropertyFacade(int32 LODIndex, const TFunctionRef<void(const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>&)>& Visit);

	/** Read a value from the facade with the property aliases resolved, or DefaultValue when the facade or the property is missing. */
	template<typename ValueType, typename GetterType>
	ValueType GetPropertyValue(const TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>& PropertyFacade, const FName PropertyName, const ValueType& DefaultValue, GetterType&& Getter) const;

	/** Set a value on every bound model facade, through the property aliases. */
	template<typename SetterType>
	void SetPropertyValue(const FName PropertyName, int32 LODIndex, SetterType&& Setter);

	TArray<TWeakPtr<::Chaos::Softs::FCollectionPropertyFacade>> CollectionPropertyFacades;
	TArray<TWeakPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>> AssetCollectionPropertyFacades;

	/** The Clothing Data this interactor drives on the Skeletal Mesh path, null on the component path. */
	UPROPERTY()
	TObjectPtr<const UDeformableSKMClothingAssetBase> ClothingAsset;
};

#undef UE_API
