// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EdGraphSchema_K2.h"
#include "PropertyBagSchema.generated.h"

#define UE_API STRUCTUTILSEDITOR_API

struct FInstancedPropertyBag;
struct FPropertyBagPropertyDesc;
class UPropertyBagHierarchyCategory;
class UPropertyBagHierarchyRoot;
class UPropertyBagHierarchySection;

/**
 * Specific property bag schema to allow customizing the requirements (e.g. supported containers).
 */
UCLASS(MinimalAPI)
class UPropertyBagSchema : public UEdGraphSchema_K2
{
	GENERATED_BODY()
public:
	UE_API virtual bool SupportsPinTypeContainer(TWeakPtr<const FEdGraphSchemaAction> SchemaAction, const FEdGraphPinType& PinType, const EPinContainerType& ContainerType) const override;

	/** Retrieves the hierarchy root from the given objects that own the property bag. Optional. */
	UE_API virtual UPropertyBagHierarchyRoot* GetHierarchyRoot(const TArray<UObject*>& ObjectsWithProperty) const;

	/** Defines the property metadata for a given property. Useful if you want to add custom data to your properties. */
	UE_API virtual TArray<UScriptStruct*> GetHierarchyPropertyMetaDataTypes(const FPropertyBagPropertyDesc& Desc) const;

	/** Defines the category type within the hierarchy. Useful if you want to subclass and add your own properties. */
	UE_API virtual TSubclassOf<UPropertyBagHierarchyCategory> GetHierarchyCategoryType() const;

	/** Defines the section type within the hierarchy. Useful if you want to subclass and add your own properties. */
	UE_API virtual TSubclassOf<UPropertyBagHierarchySection> GetHierarchySectionType() const;

	/** Post Load helper function. Override if you know what you are doing. */
	UE_API virtual void TransferPropertyBagMetadataIntoHierarchy(const FInstancedPropertyBag& PropertyBag, UPropertyBagHierarchyRoot& HierarchyRoot) const;
};

#undef UE_API
