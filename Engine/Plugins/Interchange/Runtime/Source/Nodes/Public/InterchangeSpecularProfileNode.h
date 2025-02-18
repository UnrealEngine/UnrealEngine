// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Nodes/InterchangeBaseNode.h"

#include "InterchangeSpecularProfileNode.generated.h"

UCLASS(BlueprintType)
class INTERCHANGENODES_API UInterchangeSpecularProfileNode : public UInterchangeBaseNode
{
	GENERATED_BODY()

public:

	/**
	 * Build and return a UID name for a specular profile node.
	 */
	static FString MakeNodeUid(const FStringView& NodeName);

	/**
	 * Create a new UInterchangeSpecularProfileNode and add it to NodeContainer as a translated node.
	 */
	static UInterchangeSpecularProfileNode* Create(UInterchangeBaseNodeContainer* NodeContainer, const FStringView& NodeName);

public:

	/**
	 * Return the node type name of the class. This is used when reporting errors.
	 */
	virtual FString GetTypeName() const override;

	/** Set/Get the format based on ESpecularProfileFormat */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | SpecularProfile")
	bool SetCustomFormat(uint8 Format);

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | SpecularProfile")
	bool GetCustomFormat(uint8& Format) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | SpecularProfile")
	bool GetCustomTexture(FString& TextureUid) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | SpecularProfile")
	bool SetCustomTexture(const FString& TextureUid);

private:

	IMPLEMENT_NODE_ATTRIBUTE_KEY(Format)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(Texture)
};
