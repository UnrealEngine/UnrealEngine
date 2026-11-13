// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "ClothingSimulationInteractor.h"
#include "CoreTypes.h"
#include "Math/MathFwd.h"
#include "Templates/Function.h"
#include "ClothAssetInteractor.generated.h"

namespace Chaos::Softs
{
class FCollectionPropertyConstFacade;
class FCollectionPropertyFacade;
}
struct FClothAssetInteractorPropertyBag;

UCLASS(BlueprintType, MinimalAPI)
class UChaosClothAssetInteractor : public UClothingInteractor
{
	GENERATED_BODY()
public:

	/** Set properties this interactor references, and the asset properties they were copied from.*/
	CHAOSCLOTHASSETENGINE_API void SetProperties(const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& InCollectionPropertyFacades, const TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>>& InAssetCollectionPropertyFacades);

	UE_DEPRECATED(6.0, "Use SetProperties with the asset collection property facades instead.")
	void SetProperties(const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& InCollectionPropertyFacades)
	{
		SetProperties(InCollectionPropertyFacades, {});
	}

	/** Empty references to all properties.*/
	CHAOSCLOTHASSETENGINE_API void ResetProperties();

	/** Generate a list of the properties held by the primary (first) bound model. Properties for all its LODs will be returned if LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API TArray<FName> GetAllPropertyNames(int32 LODIndex = -1) const;

	// With several bound models, a getter reads the primary (first) bound model only, and a setter writes every bound model.
	// A property only held by a later model can still be set by name. Facades shared between Clothing Data see writes from either interactor.

	/** Get the value for a property cast to float. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API float GetFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the low value for a weighted property value (same as GetFloatValue). DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API float GetLowFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the high value for a weighted property value. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API float GetHighFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the low and high values for a weighted property value. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API FVector2D GetWeightedFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, FVector2D DefaultValue = FVector2D(0., 0.)) const;

	/** Get the value for a property cast to int. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API int32 GetIntPropertyValue(const FName PropertyName, int32 LODIndex = 0, int32 DefaultValue = 0) const;

	/** Get the value for a property cast to vector. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API FVector GetVectorPropertyValue(const FName PropertyName, int32 LODIndex = 0, FVector DefaultValue = FVector(0.)) const;

	/** Get the string value for a property (typically the associated map name for weighted values). DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API FString GetStringPropertyValue(const FName PropertyName, int32 LODIndex = 0, const FString& DefaultValue = "") const;

	/** Get the value for a property cast to float, as stored in the Cloth Asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API float GetAssetFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the low value for a weighted property value, as stored in the Cloth Asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API float GetAssetLowFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the high value for a weighted property value, as stored in the Cloth Asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API float GetAssetHighFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const;

	/** Get the low and high values for a weighted property value, as stored in the Cloth Asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API FVector2D GetAssetWeightedFloatPropertyValue(const FName PropertyName, int32 LODIndex = 0, FVector2D DefaultValue = FVector2D(0., 0.)) const;

	/** Get the value for a property cast to int, as stored in the Cloth Asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API int32 GetAssetIntPropertyValue(const FName PropertyName, int32 LODIndex = 0, int32 DefaultValue = 0) const;

	/** Get the value for a property cast to vector, as stored in the Cloth Asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API FVector GetAssetVectorPropertyValue(const FName PropertyName, int32 LODIndex = 0, FVector DefaultValue = FVector(0.)) const;

	/** Get the string value for a property (typically the associated map name for weighted values), as stored in the Cloth Asset. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API FString GetAssetStringPropertyValue(const FName PropertyName, int32 LODIndex = 0, const FString& DefaultValue = "") const;

	/** Set properties from an interactor data set */
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API void SetPropertySet(const FClothAssetInteractorPropertyBag& PropertySet, int32 LODIndex = -1);

	/**Set the value for a property (if it exists). This sets the Low and High values for weighted values. All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API void SetFloatPropertyValue(const FName PropertyName, int32 LODIndex = -1, float Value = 0.f);

	/**Set the low value for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API void SetLowFloatPropertyValue(const FName PropertyName, int32 LODIndex = -1, float Value = 0.f);

	/**Set the high value for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API void SetHighFloatPropertyValue(const FName PropertyName, int32 LODIndex = -1, float Value = 0.f);

	/**Set the low and high values for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API void SetWeightedFloatPropertyValue(const FName PropertyName, int32 LODIndex = -1, FVector2D Value = FVector2D(0., 0.));

	/**Set the value for a property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API void SetIntPropertyValue(const FName PropertyName, int32 LODIndex = -1, int32 Value = 0);

	/**Set the value for a property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API void SetVectorPropertyValue(const FName PropertyName, int32 LODIndex = -1, FVector Value = FVector(0.));

	/**Set the string value for a property (if it exists). This is typically the map name associated with a property. All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API void SetStringPropertyValue(const FName PropertyName, int32 LODIndex = -1, const FString& Value = "");

	/** Reset a property to the value stored in the Cloth Asset, undoing any value set through this interactor. All LODs are reset when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = ClothProperty)
	CHAOSCLOTHASSETENGINE_API void ResetPropertyValue(const FName PropertyName, int32 LODIndex = -1);

	// Deprecated string-based key versions.
	/** Generate a list of all properties held by this interactor. Properties for all LODs will be returned if LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetAllPropertyNames instead"))
	CHAOSCLOTHASSETENGINE_API TArray<FString> GetAllProperties(int32 LODIndex = -1) const;

	/** Get the value for a property cast to float. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetFloatPropertyValue instead")
	float GetFloatValue(const FString& PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const
	{
		return GetFloatPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the low value for a weighted property value (same as GetFloatValue). DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetLowFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetLowFloatPropertyValue instead")
	float GetLowFloatValue(const FString& PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const
	{
		return GetLowFloatPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the high value for a weighted property value. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetHighFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetHighFloatPropertyValue instead")
	float GetHighFloatValue(const FString& PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const
	{
		return GetHighFloatPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the low and high values for a weighted property value. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetWeightedFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetWeightedFloatPropertyValue instead")
	FVector2D GetWeightedFloatValue(const FString& PropertyName, int32 LODIndex = 0, FVector2D DefaultValue = FVector2D(0., 0.)) const
	{
		return GetWeightedFloatPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the value for a property cast to int. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetIntPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetIntPropertyValue instead")
	int32 GetIntValue(const FString& PropertyName, int32 LODIndex = 0, int32 DefaultValue = 0) const
	{
		return GetIntPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the value for a property cast to vector. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetVectorPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetVectorPropertyValue instead")
	FVector GetVectorValue(const FString& PropertyName, int32 LODIndex = 0, FVector DefaultValue = FVector(0.)) const
	{
		return GetVectorPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the string value for a property (typically the associated map name for weighted values). DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetStringPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetStringPropertyValue instead")
	FString GetStringValue(const FString& PropertyName, int32 LODIndex = 0, const FString& DefaultValue = "") const
	{
		return GetStringPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/**Set the value for a property (if it exists). This sets the Low and High values for weighted values. All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetFloatPropertyValue instead")
	void SetFloatValue(const FString& PropertyName, int32 LODIndex = -1, float Value = 0.f)
	{
		SetFloatPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the low value for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetLowFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetLowFloatPropertyValue instead")
	void SetLowFloatValue(const FString& PropertyName, int32 LODIndex = -1, float Value = 0.f)
	{
		SetLowFloatPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the high value for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetHighFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetHighFloatPropertyValue instead")
	void SetHighFloatValue(const FString& PropertyName, int32 LODIndex = -1, float Value = 0.f)
	{
		SetHighFloatPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the low and high values for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetWeightedFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetWeightedFloatPropertyValue instead")
	void SetWeightedFloatValue(const FString& PropertyName, int32 LODIndex = -1, FVector2D Value = FVector2D(0., 0.))
	{
		SetWeightedFloatPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the value for a property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetIntPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetIntPropertyValue instead")
	void SetIntValue(const FString& PropertyName, int32 LODIndex = -1, int32 Value = 0)
	{
		SetIntPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the value for a property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetVectorPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetVectorPropertyValue instead")
	void SetVectorValue(const FString& PropertyName, int32 LODIndex = -1, FVector Value = FVector(0.))
	{
		SetVectorPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the string value for a property (if it exists). This is typically the map name associated with a property. All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "ClothProperty|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetStringPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetStringPropertyValue instead")
	void SetStringValue(const FString& PropertyName, int32 LODIndex = -1, const FString& Value = "")
	{
		SetStringPropertyValue(FName(PropertyName), LODIndex, Value);
	}

protected:
	/** One child per bound model when this interactor drives several, otherwise empty and this interactor drives its own model. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UChaosClothAssetInteractor>> ChildModelInteractors;

private:
	/** Return the first child with properties, or this interactor when there are no children. */
	const UChaosClothAssetInteractor& GetPrimaryModelInteractor() const;

	/** Return the primary (first) bound model's facade at LODIndex, or null when there is none. */
	TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade> GetPropertyFacade(int32 LODIndex) const;

	/**
	 * Return the primary (first) bound model's asset facade at LODIndex, or null when there is none.
	 * It reads the original asset values, while the property facade holds the runtime values changed by the setters.
	 */
	TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade> GetAssetPropertyFacade(int32 LODIndex) const;

	/** Visit every bound model's facade at LODIndex, or at every LOD when LODIndex is INDEX_NONE, for the aggregate setters. */
	void ForEachPropertyFacade(int32 LODIndex, const TFunctionRef<void(const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>&)>& Visit);

	TArray<TWeakPtr<::Chaos::Softs::FCollectionPropertyFacade>> CollectionPropertyFacades;
	TArray<TWeakPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>> AssetCollectionPropertyFacades;
};