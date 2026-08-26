// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNode.h"

#include "PhysicsEngine/PhysicsAsset.h"

#include "CONodeSkeletalMeshObjectMake.generated.h"

class UCONodeSkeletalMeshMake_V2;
class USkeletalMeshLODSettings;

UCLASS()
class UCONodeSkeletalMeshObjectMake : public UCustomizableObjectNode
{
public:
	GENERATED_BODY()
	
	UCONodeSkeletalMeshObjectMake();
	
	// UEdGraphNode
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	
	// UCustomizableObjectNode
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
	virtual bool CanRenamePin(const UEdGraphPin& Pin) const override;
	virtual FText GetPinEditableName(const UEdGraphPin& Pin) const override;
	virtual void SetPinEditableName(const UEdGraphPin& Pin, const FText& InValue) override;
	virtual void BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion) override;
	
	/**
	 * Get a pointer to the connected UCONodeMutableSkeletalMeshMake node.
	 * @param MacroContext The current macro stack
	 * @return A valid pointer if the node is connected, a null pointer otherwise.
	 */
	const UCONodeSkeletalMeshMake_V2* GetConnectedMutableSkeletalMeshMakeNode(TArray<const UCustomizableObjectNodeMacroInstance*>& MacroContext) const;;
	
	FString GetSkeletalMeshName(TArray<const UCustomizableObjectNodeMacroInstance*>* MacroContext = nullptr) const;
	
	UPROPERTY(EditAnywhere, Category=SkeletalMesh, meta = (ClampMin=1))
	uint16 NumLODs = 1;

	UPROPERTY()
	FMutableLODSettings LODSettings_DEPRECATED;
		
	UPROPERTY(EditAnywhere, Category = SkeletalMesh, meta = (DisplayName = "LOD Settings"))
	TObjectPtr<USkeletalMeshLODSettings> LODSettings_V2;

	/** Physics Asset assigned to the generated Skeletal Mesh. */
	UPROPERTY(EditAnywhere, Category = SkeletalMesh)
	TSoftObjectPtr<UPhysicsAsset> PhysicsAsset;

	/** Shadow Physics Asset assigned to the generated Skeletal Mesh. */
	UPROPERTY(EditAnywhere, Category = SkeletalMesh)
	TSoftObjectPtr<UPhysicsAsset> ShadowPhysicsAsset;

	/** Enable per poly collision on the generated Skeletal Mesh. */
	UPROPERTY(EditAnywhere, Category = SkeletalMesh)
	bool bEnablePerPolyCollision = false;

	/** UV density assigned to all the Material Slots of the generated Skeletal Mesh. If zero, a default of 150 is used. */
	UPROPERTY(EditAnywhere, Category = SkeletalMesh, DisplayName = "Default UV Channel Density", meta = (ClampMin = 0))
	float DefaultUVChannelDensity = 0.f;

	/** Name to use by the generated skeletal mesh object. */
	UPROPERTY()
	FEdGraphPinReference MeshNamePin;
	
	UPROPERTY()
	FEdGraphPinReference SkeletalMeshPin;

	UPROPERTY()
	FEdGraphPinReference PostProcessAnimBPPin;

	UPROPERTY()
	FEdGraphPinReference PassthroughSkeletalMeshPin;
	
private:
	UPROPERTY()
	FString SkeletalMeshName = "Default Name";
};