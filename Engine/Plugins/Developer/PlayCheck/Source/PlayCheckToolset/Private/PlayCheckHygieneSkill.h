// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/AgentSkill.h"
#include "UObject/ObjectMacros.h"

#include "PlayCheckHygieneSkill.generated.h"

/** The rules that keep a gameplay check from passing for the wrong reason, and a PASS / FAIL / INVALID helper. */
UCLASS()
class UPlayCheckHygieneSkill : public UAgentSkill
{
	GENERATED_BODY()

public:
	UPlayCheckHygieneSkill();
};
