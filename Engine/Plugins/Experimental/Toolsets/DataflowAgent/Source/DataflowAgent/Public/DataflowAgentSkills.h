// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataflowAgentToolset.h"
#include "ToolsetRegistry/AgentSkill.h"
#include "ToolsetRegistry/ToolsetRegistry.h"

#include "DataflowAgentSkills.generated.h"

UCLASS()
class UDataflowGraphEditingSkill : public UAgentSkill
{
	GENERATED_BODY()

public:
	UDataflowGraphEditingSkill()
	{
		Description = TEXT("Skill for generating and editing Dataflow graphs (simulation / deformation nodes)");
		Toolsets.Add(UDataflowAgentToolset::StaticClass());
	}

protected:
	virtual FString GeneratePrompt_Implementation(const FString& InitialInstructions) const override
	{
		// Build a simple prompt that lists available node types and forwards the initial instructions.
		FString NodeList = UDataflowAgentToolset::ListNodeTypes(true);

		FString Prompt;
		Prompt += TEXT("You are an AI assistant helping the user build and edit Unreal Engine Dataflow graphs.\n\n");
		Prompt += TEXT("Available node types:\n");
		Prompt += NodeList;
		Prompt += TEXT("\n\n");
		Prompt += InitialInstructions;
		return Prompt;
	}
};
