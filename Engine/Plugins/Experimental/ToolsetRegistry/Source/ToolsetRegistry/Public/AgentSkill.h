// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BPToolsetRegistry.h"
#include "Engine/DataAsset.h"

#include "AgentSkill.generated.h"

class UBlueprintFunctionLibrary;

UCLASS(BlueprintType)
class TOOLSETREGISTRY_API UAgentSkill : public UPrimaryDataAsset
{
	GENERATED_BODY()
public:
	/// A brief description of what the skill does or how it should be used.
	UPROPERTY(EditAnywhere, Category="AgentSkill", meta=(MultiLine=true))
	FString Description;

	/// A list of toolsets that this skill depends on.
	UPROPERTY(EditAnywhere, Category="AgentSkill")
	TArray<TSoftClassPtr<UToolsetDefinition>> Toolsets;

	/// Detailed instructions for how to use this skill and its associated tools.
	UPROPERTY(EditAnywhere, Category="AgentSkill", meta=(MultiLine=true))
	FString Instructions;

	FPrimaryAssetId GetPrimaryAssetId() const override { return FPrimaryAssetId("AgentSkills", GetFName()); }
	virtual bool NeedsLoadForTargetPlatform(const class ITargetPlatform* TargetPlatform) const override;
};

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

UCLASS(BlueprintType)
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
