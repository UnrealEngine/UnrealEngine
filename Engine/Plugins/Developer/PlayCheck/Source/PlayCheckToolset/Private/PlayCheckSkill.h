// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ToolsetRegistry/AgentSkill.h"
#include "UObject/ObjectMacros.h"

#include "PlayCheckSkill.generated.h"

/** The self-check loop: drive and film the running game with the PlayCheck toolsets, then read and judge the evidence. */
UCLASS()
class UPlayCheckSkill : public UAgentSkill
{
	GENERATED_BODY()

public:
	UPlayCheckSkill();
};
