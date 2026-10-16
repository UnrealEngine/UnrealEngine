// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "ToolsetRegistry/AgentSkill.h"

#include "PCGToolsetSkills.generated.h"

UCLASS()
class UPCGGraphGenerationSkill : public UAgentSkill
{
	GENERATED_BODY()

protected:
	virtual FString GeneratePrompt_Implementation(const FString& InitialInstructions) const override;
};
