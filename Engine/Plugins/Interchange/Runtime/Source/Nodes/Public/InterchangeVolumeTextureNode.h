// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "InterchangeTextureNode.h"

#include "InterchangeVolumeTextureNode.generated.h"


UCLASS(MinimalAPI, BlueprintType)
class UInterchangeVolumeTextureNode : public UInterchangeTextureNode
{
	GENERATED_BODY()

public:
	/** Gets whether this volume contains lookup table data that must not undergo image processing. */
	bool GetIsLookupTable(bool& AttributeValue) const
	{
		IMPLEMENT_NODE_ATTRIBUTE_GETTER(IsLookupTable, bool);
	}

	/** Sets whether this volume contains lookup table data that must not undergo image processing. */
	bool SetIsLookupTable(const bool& AttributeValue)
	{
		IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(IsLookupTable, bool)
	}

	/** Gets the number of samples along each axis of the imported LUT. */
	bool GetLookupTableGridSize(int32& AttributeValue) const
	{
		IMPLEMENT_NODE_ATTRIBUTE_GETTER(SourceGridSize, int32);
	}

	/** Sets the number of samples along each axis of the imported LUT. */
	bool SetLookupTableGridSize(const int32& AttributeValue)
	{
		IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(SourceGridSize, int32)
	}

	/**
	 * Return the node type name of the class. This is used when reporting errors.
	 */
	virtual FString GetTypeName() const override
	{
		const FString TypeName = TEXT("VolumeTextureNode");
		return TypeName;
	}

#if WITH_EDITOR
	virtual FString GetKeyDisplayName(const UE::Interchange::FAttributeKey& NodeAttributeKey) const override
	{
		if (NodeAttributeKey == Macro_CustomSourceGridSizeKey)
		{
			return TEXT("LUT Grid Size");
		}
		return Super::GetKeyDisplayName(NodeAttributeKey);
	}

	virtual FString GetAttributeCategory(const UE::Interchange::FAttributeKey& NodeAttributeKey) const override
	{
		if (NodeAttributeKey == Macro_CustomSourceGridSizeKey)
		{
			return TEXT("Lookup Table");
		}
		return Super::GetAttributeCategory(NodeAttributeKey);
	}

	virtual bool ShouldHideAttribute(const UE::Interchange::FAttributeKey& NodeAttributeKey) const override
	{
		if (NodeAttributeKey == Macro_CustomIsLookupTableKey)
		{
			return true;
		}
		return Super::ShouldHideAttribute(NodeAttributeKey);
	}
#endif

private:
	/** Attribute key for whether this node contains lookup table data. */
	IMPLEMENT_NODE_ATTRIBUTE_KEY(IsLookupTable)

	/** Attribute key for the source LUT edge length. */
	IMPLEMENT_NODE_ATTRIBUTE_KEY(SourceGridSize)

};
