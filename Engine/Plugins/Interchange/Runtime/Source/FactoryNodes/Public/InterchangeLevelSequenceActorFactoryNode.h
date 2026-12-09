// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterchangeActorFactoryNode.h"

#include "InterchangeLevelSequenceActorFactoryNode.generated.h"

#define UE_API INTERCHANGEFACTORYNODES_API

UCLASS(MinimalAPI, BlueprintType)
class UInterchangeLevelSequenceActorFactoryNode : public UInterchangeActorFactoryNode
{
	GENERATED_BODY()

public:
	UE_API UClass* GetObjectClass() const override;

	/** UID of the UInterchangeLevelSequenceFactoryNode whose ULevelSequence asset this actor plays. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceActor")
	UE_API bool GetCustomLevelSequenceFactoryNodeUid(FString& AttributeValue) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceActor")
	UE_API bool SetCustomLevelSequenceFactoryNodeUid(const FString& AttributeValue);

	/** If true, the spawned ALevelSequenceActor auto-plays (and loops indefinitely) at runtime. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceActor")
	UE_API bool GetCustomAutoPlay(bool& AttributeValue) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceActor")
	UE_API bool SetCustomAutoPlay(const bool& AttributeValue);

private:
	const UE::Interchange::FAttributeKey Macro_CustomLevelSequenceFactoryNodeUidKey = UE::Interchange::FAttributeKey(TEXT("LevelSequenceFactoryNodeUid"));
	const UE::Interchange::FAttributeKey Macro_CustomAutoPlayKey = UE::Interchange::FAttributeKey(TEXT("AutoPlay"));
};

#undef UE_API
