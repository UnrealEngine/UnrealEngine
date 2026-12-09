// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "ChaosDeformableBase/DeformableAssetInteractorBase.h"
#include "ClothAssetInteractor.generated.h"

struct FClothAssetInteractorPropertyBag;

/** Cloth runtime property interactor; adds the cloth property aliases and the interactor property sets. */
UCLASS(BlueprintType, MinimalAPI)
class UChaosClothAssetInteractor : public UChaosDeformableAssetInteractorBase
{
	GENERATED_BODY()
public:

	/** Set properties from an interactor data set */
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property", Meta = (Keywords = "Cloth"))
	CHAOSCLOTHASSETENGINE_API void SetPropertySet(const FClothAssetInteractorPropertyBag& PropertySet, int32 LODIndex = -1);

	// Deprecated string-based key versions.
	/** Generate a list of all properties held by this interactor. Properties for all LODs will be returned if LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetAllPropertyNames instead"))
	CHAOSCLOTHASSETENGINE_API TArray<FString> GetAllProperties(int32 LODIndex = -1) const;

	/** Get the value for a property cast to float. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetFloatPropertyValue instead")
	float GetFloatValue(const FString& PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const
	{
		return GetFloatPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the low value for a weighted property value (same as GetFloatValue). DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetLowFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetLowFloatPropertyValue instead")
	float GetLowFloatValue(const FString& PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const
	{
		return GetLowFloatPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the high value for a weighted property value. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetHighFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetHighFloatPropertyValue instead")
	float GetHighFloatValue(const FString& PropertyName, int32 LODIndex = 0, float DefaultValue = 0.f) const
	{
		return GetHighFloatPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the low and high values for a weighted property value. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetWeightedFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetWeightedFloatPropertyValue instead")
	FVector2D GetWeightedFloatValue(const FString& PropertyName, int32 LODIndex = 0, FVector2D DefaultValue = FVector2D(0., 0.)) const
	{
		return GetWeightedFloatPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the value for a property cast to int. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetIntPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetIntPropertyValue instead")
	int32 GetIntValue(const FString& PropertyName, int32 LODIndex = 0, int32 DefaultValue = 0) const
	{
		return GetIntPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the value for a property cast to vector. DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetVectorPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetVectorPropertyValue instead")
	FVector GetVectorValue(const FString& PropertyName, int32 LODIndex = 0, FVector DefaultValue = FVector(0.)) const
	{
		return GetVectorPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/** Get the string value for a property (typically the associated map name for weighted values). DefaultValue will be returned if the property is not found.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use GetStringPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use GetStringPropertyValue instead")
	FString GetStringValue(const FString& PropertyName, int32 LODIndex = 0, const FString& DefaultValue = "") const
	{
		return GetStringPropertyValue(FName(PropertyName), LODIndex, DefaultValue);
	}

	/**Set the value for a property (if it exists). This sets the Low and High values for weighted values. All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetFloatPropertyValue instead")
	void SetFloatValue(const FString& PropertyName, int32 LODIndex = -1, float Value = 0.f)
	{
		SetFloatPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the low value for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetLowFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetLowFloatPropertyValue instead")
	void SetLowFloatValue(const FString& PropertyName, int32 LODIndex = -1, float Value = 0.f)
	{
		SetLowFloatPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the high value for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetHighFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetHighFloatPropertyValue instead")
	void SetHighFloatValue(const FString& PropertyName, int32 LODIndex = -1, float Value = 0.f)
	{
		SetHighFloatPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the low and high values for a weighted property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetWeightedFloatPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetWeightedFloatPropertyValue instead")
	void SetWeightedFloatValue(const FString& PropertyName, int32 LODIndex = -1, FVector2D Value = FVector2D(0., 0.))
	{
		SetWeightedFloatPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the value for a property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetIntPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetIntPropertyValue instead")
	void SetIntValue(const FString& PropertyName, int32 LODIndex = -1, int32 Value = 0)
	{
		SetIntPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the value for a property (if it exists). All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetVectorPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetVectorPropertyValue instead")
	void SetVectorValue(const FString& PropertyName, int32 LODIndex = -1, FVector Value = FVector(0.))
	{
		SetVectorPropertyValue(FName(PropertyName), LODIndex, Value);
	}

	/**Set the string value for a property (if it exists). This is typically the map name associated with a property. All LODs will be set when LODIndex = -1.*/
	UFUNCTION(BlueprintCallable, Category = "Deformable|Property|Deprecated", meta = (DeprecatedFunction = "Note", DeprecationMessage = "Use SetStringPropertyValue instead"))
	UE_DEPRECATED(5.7, "Use SetStringPropertyValue instead")
	void SetStringValue(const FString& PropertyName, int32 LODIndex = -1, const FString& Value = "")
	{
		SetStringPropertyValue(FName(PropertyName), LODIndex, Value);
	}

protected:
	//~ Begin UChaosDeformableAssetInteractorBase interface
	virtual const TMap<FName, TArray<FName>>& GetPropertyAliases() const override;
	//~ End UChaosDeformableAssetInteractorBase interface
};