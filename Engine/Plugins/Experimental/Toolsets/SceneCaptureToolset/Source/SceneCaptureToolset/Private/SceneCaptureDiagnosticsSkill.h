// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/AgentSkill.h"
#include "UObject/ObjectMacros.h"

#include "SceneCaptureDiagnosticsSkill.generated.h"

/** Workflow for selecting scene captures and interpreting diagnostic comparisons. */
UCLASS()
class USceneCaptureDiagnosticsSkill : public UAgentSkill
{
	GENERATED_BODY()

public:
	USceneCaptureDiagnosticsSkill();
};
