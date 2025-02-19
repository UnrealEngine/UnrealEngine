// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InterchangeActorFactoryNode.h"

#include "InterchangeHeterogeneousVolumeActorFactoryNode.generated.h"

UCLASS(BlueprintType)
class INTERCHANGEFACTORYNODES_API UInterchangeHeterogeneousVolumeActorFactoryNode : public UInterchangeActorFactoryNode
{
	GENERATED_BODY()

public:
	UClass* GetObjectClass() const override;

	/** Gets the Uid of the material that should be assigned to the spawned HeterogeneousVolumeActor at its single material slot */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | HeterogeneousVolumeActor")
	bool GetCustomVolumetricMaterialUid(FString& MaterialFactoryNodeUid) const;

	/** Sets the Uid of the material that should be assigned to the spawned HeterogeneousVolumeActor at its single material slot */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | HeterogeneousVolumeActor")
	bool SetCustomVolumetricMaterialUid(const FString& MaterialFactoryNodeUid);

private:
	IMPLEMENT_NODE_ATTRIBUTE_KEY(MaterialDependency)
};
