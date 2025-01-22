// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNodeComponent.h"

#include "CustomizableObjectNodeComponentMeshBase.generated.h"


UENUM()
enum class ECustomizableObjectAutomaticLODStrategy : uint8
{
	// Use the same strategy than the parent component. If root, then use "Manual".
	Inherited = 0 UMETA(DisplayName = "Inherit from parent component"),
	// Don't try to generate LODs automatically for the child nodes. Only the ones tha explicitely define them will be used.
	Manual = 1 UMETA(DisplayName = "Only manually created LODs"),
	/** Automatic LODs from Mesh will try to replicate the explicit graph connections to higher LODs.
	 *
	 * For example, given a Mesh with n LODs connected to a Component m-th LOD, LODs m1, m2... will be automatically connected
	 * using Mesh LODs n1, n2.
	 *
	 * Note: If the mesh section is disabled at LOD 'n' or doesn't exist, it will not be added from that LOD onwards.
	 * Note: If the mesh section uses a different MaterialSlot at LOD 'n', it will not be added from that LOD onwards.
	 */
	AutomaticFromMesh = 2 UMETA(DisplayName = "Automatic from mesh")
};


UCLASS()
class CUSTOMIZABLEOBJECTEDITOR_API UCustomizableObjectNodeComponentMeshBase : public UCustomizableObjectNodeComponent
{
	GENERATED_BODY()
	
public:
	// UEdGraphNode interface
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual bool GetCanRenameNode() const override { return true; }

	// UCustomizableObjectNode interface
	virtual bool IsSingleOutputNode() const override;

	UPROPERTY(EditAnywhere, Category = ComponentMesh)
	int32 NumLODs = 1;
	
	UPROPERTY(EditAnywhere, Category = ComponentMesh, DisplayName = "Auto LOD Strategy")
	ECustomizableObjectAutomaticLODStrategy AutoLODStrategy = ECustomizableObjectAutomaticLODStrategy::AutomaticFromMesh;
	
	UPROPERTY()
	TArray<FEdGraphPinReference> LODPins;
	
	UPROPERTY()
	FEdGraphPinReference OutputPin;
};