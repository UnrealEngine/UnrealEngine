// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"

#include "ToolsetRegistry/UToolsetRegistry.h"

#include "AgentSkill.generated.h"

class UBlueprintFunctionLibrary;

/// Detailed information about a specific AgentSkill.
USTRUCT(BlueprintType)
struct FAgentSkillDetails
{
	GENERATED_USTRUCT_BODY()
public:
	/// The names of the toolsets the skill depends on.
	UPROPERTY(BlueprintReadWrite, Category = "AgentSkill")
	TArray<FString> Toolsets;

	/// Detailed information about how to use the skill.
	UPROPERTY(BlueprintReadWrite, Category = "AgentSkill")
	FString Instructions;
};

UCLASS(Blueprintable)
class TOOLSETREGISTRY_API UAgentSkill : public UObject
{
	GENERATED_BODY()
public:
	/// A brief description of what the skill does or how it should be used.
	UPROPERTY(EditDefaultsOnly, Category="AgentSkill", meta=(MultiLine=true))
	FString Description;

	/// Returns detailed information about how to use this skill.
	FAgentSkillDetails GetDetails() const;

protected:
	/// Generates the final prompt text for the Agent Skill.
	UFUNCTION(BlueprintNativeEvent, Category="AgentSkill")
	FString GeneratePrompt(const FString& InitialInstructions) const;
	virtual FString GeneratePrompt_Implementation(const FString& InitialInstructions) const
	{
		return InitialInstructions;
	}

	/// A list of toolsets that this skill depends on.
	UPROPERTY(EditDefaultsOnly, Category = "AgentSkill")
	TArray<TSoftClassPtr<UToolsetDefinition>> Toolsets;

	/// Detailed instructions for how to use this skill and its associated tools.
	UPROPERTY(EditDefaultsOnly, Category = "AgentSkill", meta = (MultiLine = true))
	FString Instructions;

	friend class FAgentSkillSpec;
};



UCLASS(BlueprintType, Hidden)
class TOOLSETREGISTRY_API UAgentSkillToolset : public UToolsetDefinition
{
	GENERATED_BODY()
public:
	/**
	 * Gets a summary of all AgentSkills in the project.
	 * @return A dictionary where the key is the Skill path and the value is a description.
	 */ 
	UFUNCTION(BlueprintCallable, Category="Agent Skill")
	static TMap<FString, FString> ListSkills();

	/** 
	 * Returns detailed information about a specific set of AgentSkills.
	 * @param SkillPaths A list of paths to the AgentSkills to retrieve.
	 * @return A dictionary where the key is the Skill path and the value is detailed info.
	 */	
	UFUNCTION(BlueprintCallable, Category = "Agent Skill")
	static TMap<FString, FAgentSkillDetails> GetSkills(const TArray<FString>& SkillPaths);
};
