// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EntityStreamingCellAsset.generated.h"

class FObjectPreSaveRootContext;
class FObjectPostSaveRootContext;

UCLASS()
class UEntityStreamingCellAsset : public UObject
{
	GENERATED_UCLASS_BODY()

public:
	UPROPERTY()
	TArray<TObjectPtr<UObject>> Entities;

#if WITH_EDITOR
	virtual void PreSaveRoot(FObjectPreSaveRootContext ObjectSaveContext) override;
	virtual void PostSaveRoot(FObjectPostSaveRootContext ObjectSaveContext) override;
#endif
};
