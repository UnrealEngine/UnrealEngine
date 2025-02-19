// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Nodes/InterchangeFactoryBaseNode.h"
#include "Volume/InterchangeVolumeDefinitions.h"

#include "InterchangeSparseVolumeTextureFactoryNode.generated.h"

UCLASS(BlueprintType)
class INTERCHANGEFACTORYNODES_API UInterchangeSparseVolumeTextureFactoryNode : public UInterchangeFactoryBaseNode
{
	GENERATED_BODY()

public:
	virtual FString GetTypeName() const override;
	virtual class UClass* GetObjectClass() const override;

public:
	/** Gets the data type of the AttributesA texture of the SparseVolumeTexture we'll create */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool GetCustomAttributesAFormat(EInterchangeSparseVolumeTextureFormat& Format) const;

	/** Sets the data type of the AttributesA texture of the SparseVolumeTexture we'll create */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool SetCustomAttributesAFormat(EInterchangeSparseVolumeTextureFormat Format);

	/** Gets the data type of the AttributesB texture of the SparseVolumeTexture we'll create */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool GetCustomAttributesBFormat(EInterchangeSparseVolumeTextureFormat& Format) const;

	/** Sets the data type of the AttributesB texture of the SparseVolumeTexture we'll create */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool SetCustomAttributesBFormat(EInterchangeSparseVolumeTextureFormat Format);

	/** Gets the grid name and component index that will be assigned to the AttributesA texture, channel X (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool GetCustomAttributesAChannelX(FString& GridNameAndComponentIndex) const;

	/** Sets the grid name and component index that will be assigned to the AttributesA texture, channel X (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool SetCustomAttributesAChannelX(FString GridNameAndComponentIndex);

	/** Gets the grid name and component index that will be assigned to the AttributesA texture, channel Y (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool GetCustomAttributesAChannelY(FString& GridNameAndComponentIndex) const;

	/** Sets the grid name and component index that will be assigned to the AttributesA texture, channel Y (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool SetCustomAttributesAChannelY(FString GridNameAndComponentIndex);

	/** Gets the grid name and component index that will be assigned to the AttributesA texture, channel Z (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool GetCustomAttributesAChannelZ(FString& GridNameAndComponentIndex) const;

	/** Sets the grid name and component index that will be assigned to the AttributesA texture, channel Z (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool SetCustomAttributesAChannelZ(FString GridNameAndComponentIndex);

	/** Gets the grid name and component index that will be assigned to the AttributesA texture, channel W (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool GetCustomAttributesAChannelW(FString& GridNameAndComponentIndex) const;

	/** Sets the grid name and component index that will be assigned to the AttributesA texture, channel W (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool SetCustomAttributesAChannelW(FString GridNameAndComponentIndex);

	/** Gets the grid name and component index that will be assigned to the AttributesB texture, channel X (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool GetCustomAttributesBChannelX(FString& GridNameAndComponentIndex) const;

	/** Sets the grid name and component index that will be assigned to the AttributesB texture, channel X (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool SetCustomAttributesBChannelX(FString GridNameAndComponentIndex);

	/** Gets the grid name and component index that will be assigned to the AttributesB texture, channel Y (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool GetCustomAttributesBChannelY(FString& GridNameAndComponentIndex) const;

	/** Sets the grid name and component index that will be assigned to the AttributesB texture, channel Y (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool SetCustomAttributesBChannelY(FString GridNameAndComponentIndex);

	/** Gets the grid name and component index that will be assigned to the AttributesB texture, channel Z (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool GetCustomAttributesBChannelZ(FString& GridNameAndComponentIndex) const;

	/** Sets the grid name and component index that will be assigned to the AttributesB texture, channel Z (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool SetCustomAttributesBChannelZ(FString GridNameAndComponentIndex);

	/** Gets the grid name and component index that will be assigned to the AttributesB texture, channel W (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool GetCustomAttributesBChannelW(FString& GridNameAndComponentIndex) const;

	/** Sets the grid name and component index that will be assigned to the AttributesB texture, channel W (e.g. "density_0" or "temperature_2") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool SetCustomAttributesBChannelW(FString GridNameAndComponentIndex);

	/** Gets the animation ID of the volume nodes that were grouped together to create this animated SparseVolumeTextureFactoryNode, if any */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool GetCustomAnimationID(FString& OutAnimationID) const;

	/** Sets the animation ID of the volume nodes that were grouped together to create this animated SparseVolumeTextureFactoryNode, if any */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material")
	bool SetCustomAnimationID(const FString& InAnimationID);

private:
	IMPLEMENT_NODE_ATTRIBUTE_KEY(AttributesADataType)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(AttributesBDataType)

	IMPLEMENT_NODE_ATTRIBUTE_KEY(AttributesAChannelX)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(AttributesAChannelY)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(AttributesAChannelZ)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(AttributesAChannelW)

	IMPLEMENT_NODE_ATTRIBUTE_KEY(AttributesBChannelX)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(AttributesBChannelY)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(AttributesBChannelZ)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(AttributesBChannelW)

	IMPLEMENT_NODE_ATTRIBUTE_KEY(AnimationID)
};
