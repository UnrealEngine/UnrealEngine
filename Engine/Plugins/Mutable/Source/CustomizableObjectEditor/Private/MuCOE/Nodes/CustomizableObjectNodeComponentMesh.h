// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CONodeMutableSkeletalMeshMake.h"
#include "CONodeSkeletalMeshMake.h"
#include "CustomizableObjectNodeComponent.h"
#include "CustomizableObjectNodeComponentMeshBase.h"
#include "MuR/System.h"

#include "CustomizableObjectNodeComponentMesh.generated.h"

class UMaterialInterface;

UENUM()
enum class ECustomizableObjectSelectionOverride : uint8
{
	NoOverride = 0 UMETA(DisplayName = "No Override"),
	Disable    = 1 UMETA(DisplayName = "Disable"    ),
	Enable     = 2 UMETA(DisplayName = "Enable"     )
};


UCLASS()
class UCustomizableObjectNodeComponentMesh : public UCustomizableObjectNodeComponent, public ICustomizableObjectNodeComponentMeshInterface
{
	GENERATED_BODY()

public:
	
	UCustomizableObjectNodeComponentMesh();
	
	// UObject interface
	virtual void BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion) override;

	// UEdGraphNode interface
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;

	//UCustomizableObjectNode interface
	virtual bool IsSingleOutputNode() const override;
	virtual bool CanConnect(const UEdGraphPin* InOwnedInputPin, const UEdGraphPin* InOutputPin, bool& bOutIsOtherNodeBlocklisted,
		bool& bOutArePinsCompatible) const override;
	
	// Own interface
	FEdGraphPinReference GetOverlayMaterialAssetPin() const;

	// ComponentMesh Interface
	virtual int32 GetNumLODs() override;
	virtual const TArray<FEdGraphPinReference>& GetLODPins() const override;
	virtual UEdGraphPin* GetOutputPin() const override;
	virtual void SetOutputPin(const UEdGraphPin* Pin) override;
	virtual const UCustomizableObjectNode* GetOwningNode() const override;
	
	// Methods bellow are designed to provide the data this node before hosted but that now lives inside the node connected to the SKM pin.

	/**
	 * Get a pointer to the connected UCONodeSkeletalMeshMake node.
	 * @param MacroContext The current macro stack
	 * @return A valid pointer if the node is connected, a null pointer otherwise.
	 */
	const UCONodeSkeletalMeshMake* GetConnectedSkeletalMeshMakeNode(TArray<const UCustomizableObjectNodeMacroInstance*>& MacroContext) const;
	
	/**
	 * Get a pointer to the connected UCONodeMutableSkeletalMeshMake node.
	 * @param MacroContext The current macro stack
	 * @return A valid pointer if the node is connected, a null pointer otherwise.
	 */
	const UCONodeMutableSkeletalMeshMake* GetConnectedMutableSkeletalMeshMakeNode(TArray<const UCustomizableObjectNodeMacroInstance*>& MacroContext) const;
	
	/** All the Skeletal Meshes generated for this component will use the Reference Skeletal Mesh properties
	 * for everything Mutable doesn't create or modify. This includes data like LOD distances, Physics
	 * properties, Bounding Volumes, Base Skeleton, and more.
	 *
	 * The Reference Skeletal Mesh can be used as a placeholder mesh when there are too many actors or in 
	 * situations of stress where the generation of the Skeletal Mesh might take a few seconds to complete. */
	UPROPERTY(EditAnywhere, Category = ComponentMesh)
	TObjectPtr<USkeletalMesh> ReferenceSkeletalMesh;

	/** LOD reduction settings to apply on top of the LOD settings of the Reference Skeletal Mesh. */
	UPROPERTY()
	TArray<FLODReductionSettings> LODReductionSettings_DEPRECATED;

	UPROPERTY()
	TSoftObjectPtr<UMaterialInterface> OverlayMaterial_DEPRECATED;

	UPROPERTY()
	FMutableLODSettings LODSettings_DEPRECATED;

	UPROPERTY()
	int32 NumLODs_DEPRECATED = 1;

	UPROPERTY()
	FEdGraphPinReference SkeletalMeshPin;
	
	UPROPERTY()
	TArray<FEdGraphPinReference> LODPins_DEPRECATED;

	UPROPERTY()
	FEdGraphPinReference OverlayMaterialPin;
};
