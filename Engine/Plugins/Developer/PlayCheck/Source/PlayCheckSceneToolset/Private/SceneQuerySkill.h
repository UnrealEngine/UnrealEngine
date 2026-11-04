// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/AgentSkill.h"
#include "UObject/ObjectMacros.h"

#include "SceneQuerySkill.generated.h"

/** Reading the running game's scene as data: what is where relative to the player, and how it moved, from SceneQueryToolset. */
UCLASS()
class USceneQuerySkill : public UAgentSkill
{
	GENERATED_BODY()

public:
	USceneQuerySkill();
};
