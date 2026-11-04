// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "BotInstancedObject.generated.h"

/** Base for objects authored inline in bot assets. Resolves its world through the owning bot or bots subsystem. */
UCLASS(Abstract, EditInlineNew, DefaultToInstanced, CollapseCategories)
class GAMEPLAYBOTS_API UBotInstancedObject : public UObject
{
	GENERATED_BODY()

public:
	virtual UWorld* GetWorld() const override;
};
