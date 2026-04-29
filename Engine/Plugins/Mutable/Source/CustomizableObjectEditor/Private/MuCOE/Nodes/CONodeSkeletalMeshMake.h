// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNodeMeshInterface.h"
#include "MuCOE/Nodes/SCustomizableObjectNode.h"

#include "CONodeSkeletalMeshMake.generated.h"

class UCONodeMutableSkeletalMeshMake;

USTRUCT()
struct FBoneToRemove
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, Category = SkeletalMesh)
	FName BoneName;
	
	UPROPERTY(EditAnywhere, Category = SkeletalMesh)
	bool bOnlyRemoveChildren = false;
};


USTRUCT()
struct FLODReductionSettings
{
	GENERATED_USTRUCT_BODY()

	/** Selects which bones will be removed from the final skeleton
	* BoneName: Name of the bone that will be removed. Its children will be removed too.
	* Remove Only Children: If true, only the children of the selected bone will be removed. The selected bone will remain.
	*/
	UPROPERTY(EditAnywhere, Category = SkeletalMesh, meta=(TitleProperty="BoneName"))	
	TArray<FBoneToRemove> BonesToRemove;
};


UCLASS()
class UCONodeSkeletalMeshMake : public UCustomizableObjectNode
{
public:
	GENERATED_BODY()
	
	UCONodeSkeletalMeshMake();
	
	// UEdGraphNode
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	
	// UCustomizableObjectNode
	virtual void AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins) override;
	virtual bool CanRenamePin(const UEdGraphPin& Pin) const override;
	virtual FText GetPinEditableName(const UEdGraphPin& Pin) const override;
	virtual void SetPinEditableName(const UEdGraphPin& Pin, const FText& InValue) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion) override;
	
	/**
	 * Get a pointer to the connected UCONodeMutableSkeletalMeshMake node.
	 * @param MacroContext The current macro stack
	 * @return A valid pointer if the node is connected, a null pointer otherwise.
	 */
	const UCONodeMutableSkeletalMeshMake* GetConnectedMutableSkeletalMeshMakeNode(TArray<const UCustomizableObjectNodeMacroInstance*>& MacroContext) const;;
	
	FString GetSkeletalMeshName(TArray<const UCustomizableObjectNodeMacroInstance*>* MacroContext = nullptr) const;
	
	UPROPERTY(EditAnywhere, Category=SkeletalMesh, meta = (ClampMin=1))
	uint16 NumLODs = 1;
	
	UPROPERTY(EditAnywhere, Category = SkeletalMesh)
	FMutableLODSettings LODSettings;
	
	UPROPERTY(EditAnywhere, EditFixedSize, Category=SkeletalMesh)
	TArray<FLODReductionSettings> LODReductionSettings;
	
	/** Name to use by the generated skeletal mesh object. */
	UPROPERTY()
	FEdGraphPinReference MeshNamePin;
	
	UPROPERTY()
	FEdGraphPinReference SkeletalMeshPin;
	
	UPROPERTY()
	FEdGraphPinReference PassthroughSkeletalMeshPin;
	
private:
	UPROPERTY()
	FString SkeletalMeshName = "Default Name";
};