// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "ToolsetRegistry/AgentSkill.h"
#include "UObject/ObjectMacros.h"

#include "MeshPartitionToolsetSkills.generated.h"

/** Loads maintained Mesh Partition Markdown instructions when a skill is requested through the editor. */
UCLASS(Abstract)
class UMeshPartitionMarkdownSkill : public UAgentSkill
{
	GENERATED_BODY()

protected:
	virtual FString GeneratePrompt_Implementation(const FString& InitialInstructions) const override;

	/** Path of the Markdown file, relative to the Skills directory of the MeshPartition plugin. */
	FString SkillFile;
};

/** Entry point for MeshTerrain guidance; directs agents to the relevant specialist skills. */
UCLASS()
class UMeshPartitionSkill : public UMeshPartitionMarkdownSkill
{
	GENERATED_BODY()

public:
	UMeshPartitionSkill()
	{
		Description = TEXT("Guide MeshTerrain (Mesh Partition) terrain work: choosing MeshTerrain or Landscape, base setup, weight channels, modifier stacks, verification of silent failures and building from a reference.");
		SkillFile = TEXT("SKILL.md");
	}
};

/** Set up a new MeshTerrain level, from sizing to the first density remesh. */
UCLASS()
class UMeshPartitionBaseSetupSkill : public UMeshPartitionMarkdownSkill
{
	GENERATED_BODY()

public:
	UMeshPartitionBaseSetupSkill()
	{
		Description = TEXT("Set up a new MeshTerrain level: conventions, sizing, creating the Mesh Partition, project-owned definition, material, weight channels, transformer pipelines, priority layers and the first density remesh.");
		SkillFile = TEXT("base-setup/SKILL.md");
	}
};

/** Plan or review how Spline, Remesh, Boolean and Water modifiers stack. */
UCLASS()
class UMeshPartitionModifierStackSkill : public UMeshPartitionMarkdownSkill
{
	GENERATED_BODY()

public:
	UMeshPartitionModifierStackSkill()
	{
		Description = TEXT("Plan or review a MeshTerrain modifier stack: layer ordering, blend modes, spline patterns, Remesh, Boolean, Water bodies, custom Blueprint tools and derived weight data.");
		SkillFile = TEXT("modifier-stack/SKILL.md");
	}
};

/** Verify MeshTerrain edits and diagnose modifiers that silently do nothing. */
UCLASS()
class UMeshPartitionVerificationSkill : public UMeshPartitionMarkdownSkill
{
	GENERATED_BODY()

public:
	UMeshPartitionVerificationSkill()
	{
		Description = TEXT("Verify MeshTerrain edits and diagnose silent failures: the verify loop, saving external actor packages, causes of modifiers that do nothing, and rebuild cost.");
		SkillFile = TEXT("verification/SKILL.md");
	}
};

/** Build a MeshTerrain to match a reference, graded by measurement. */
UCLASS()
class UMeshPartitionReferenceWorkflowSkill : public UMeshPartitionMarkdownSkill
{
	GENERATED_BODY()

public:
	UMeshPartitionReferenceWorkflowSkill()
	{
		Description = TEXT("Build a MeshTerrain to match a concept image, video or other reference: reconstruct the reference first, use matched cameras and grade each pass by measurement.");
		SkillFile = TEXT("reference-workflow/SKILL.md");
	}
};
