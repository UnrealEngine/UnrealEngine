// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Nodes/InterchangeFactoryBaseNode.h"

#include "InterchangeSpecularProfileFactoryNode.generated.h"

enum class ESpecularProfileFormat : uint8;

UCLASS(BlueprintType)
class INTERCHANGEFACTORYNODES_API UInterchangeSpecularProfileFactoryNode : public UInterchangeFactoryBaseNode
{
	GENERATED_BODY()

public:

	/**
	 * Return the node type name of the class. This is used when reporting errors.
	 */
	virtual FString GetTypeName() const override;

	virtual class UClass* GetObjectClass() const override;

	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | SpecularProfile")
	bool SetCustomFormat(ESpecularProfileFormat Format);

	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | SpecularProfile")
	bool GetCustomFormat(ESpecularProfileFormat& Format) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | SpecularProfile")
	bool GetCustomTexture(FString& TextureUid) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | SpecularProfile")
	bool SetCustomTexture(const FString& TextureUid);

private:

	IMPLEMENT_NODE_ATTRIBUTE_KEY(Format)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(Texture)
};
