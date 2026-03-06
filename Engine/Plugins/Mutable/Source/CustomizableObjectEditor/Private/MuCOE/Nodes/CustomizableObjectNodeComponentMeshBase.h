// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "CustomizableObjectNodeComponentMeshBase.generated.h"


UINTERFACE(MinimalAPI, Blueprintable)
class UCustomizableObjectNodeComponentMeshInterface : public UInterface
{
	GENERATED_BODY()
};


class ICustomizableObjectNodeComponentMeshInterface
{
	GENERATED_BODY()

public:

	/** Returns the num of Lods set in the Mesh Component Node */
	virtual int32 GetNumLODs() = 0;

	/** Returns a reference to an array with all the LOD pins of the Mesh Component Node */
	virtual TArray<FEdGraphPinReference>& GetLODPins();

	/** Returns a const reference to an array with all the LOD pins of the Mesh Component Node */
	virtual const TArray<FEdGraphPinReference>& GetLODPins() const = 0;

	/** Returns the output pin of the mesh component node */
	virtual UEdGraphPin* GetOutputPin() const = 0;

	/** Sets the output pin of the mesh component node */
	virtual void SetOutputPin(const UEdGraphPin* Pin) = 0;

	/** Returns a pointer to the node that owns this interface */
	virtual const UCustomizableObjectNode* GetOwningNode() const = 0;
};
