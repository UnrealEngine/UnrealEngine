// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Nodes/InterchangeBaseNode.h"

#include "InterchangeMaterialReferenceNode.generated.h"

/**
 * Describes a reference to an existing (as in, not imported) material.
 *
 * The idea is that mesh / actor nodes can reference one of these nodes as a slot dependency, and
 * Interchange will assign that existing material to the corresponding slot during import
 */
UCLASS(BlueprintType)
class INTERCHANGENODES_API UInterchangeMaterialReferenceNode : public UInterchangeBaseNode
{
	GENERATED_BODY()

public:
	virtual FString GetTypeName() const override;

public:
	/** Gets the content path of the target material (e.g. "/Game/MyFolder/Red.Red") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material Reference")
	bool GetCustomContentPath(FString& AttributeValue) const;

	/** Sets the content path of the target material (e.g. "/Game/MyFolder/Red.Red") */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Material Reference")
	bool SetCustomContentPath(const FString& AttributeValue) const;

private:
	IMPLEMENT_NODE_ATTRIBUTE_KEY(ContentPath);
};
