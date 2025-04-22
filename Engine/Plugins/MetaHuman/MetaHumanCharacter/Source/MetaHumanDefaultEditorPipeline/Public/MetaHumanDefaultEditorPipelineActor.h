// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterEditorActor.h"

#include "MetaHumanDefaultEditorPipelineActor.generated.h"

/**
 * A preview actor that supports all features of the MetaHuman Default Character Pipeline
 */
UCLASS()
class AMetaHumanDefaultEditorPipelineActor : public AMetaHumanCharacterEditorActor
{
	GENERATED_BODY()

public:

	AMetaHumanDefaultEditorPipelineActor();

	// Begin IMetaHumanCharacterEditorActorInterface
	virtual void InitializeMetaHumanCharacterEditorActor(
		TNotNull<const UMetaHumanCharacterInstance*> InCharacterInstance,
		TNotNull<UMetaHumanCharacter*> InCharacter,
		TNotNull<USkeletalMesh*> InFaceMesh,
		TNotNull<USkeletalMesh*> InBodyMesh,
		int32 InNumLODs,
		const TArray<int32>& InFaceLODMapping,
		const TArray<int32>& InBodyLODMapping) override;
	// End IMetaHumanCharacterEditorActorInterface

protected:
	virtual void OnInstanceUpdated();

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character")
	TObjectPtr<class UGroomComponent> HairComponent;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character")
	TObjectPtr<class UGroomComponent> EyebrowsComponent;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character")
	TObjectPtr<class UGroomComponent> BeardComponent;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character")
	TObjectPtr<class UGroomComponent> MustacheComponent;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character")
	TObjectPtr<class UGroomComponent> EyelashesComponent;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character")
	TObjectPtr<class UGroomComponent> PeachfuzzComponent;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character")
	TObjectPtr<class USkeletalMeshComponent> TopComponent;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character")
	TObjectPtr<class USkeletalMeshComponent> BottomComponent;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character")
	TObjectPtr<class USkeletalMeshComponent> ShoesComponent;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character")
	TArray<TObjectPtr<class UChaosClothComponent>> ClothComponents;
};
