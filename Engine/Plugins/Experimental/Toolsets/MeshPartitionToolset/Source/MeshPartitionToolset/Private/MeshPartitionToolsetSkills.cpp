// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionToolsetSkills.h"

#include "Containers/UnrealString.h"
#include "Interfaces/IPluginManager.h"
#include "Logging/LogMacros.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Templates/SharedPointer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPartitionToolsetSkills)

DEFINE_LOG_CATEGORY_STATIC(LogMeshPartitionToolset, Log, All);

FString UMeshPartitionMarkdownSkill::GeneratePrompt_Implementation(const FString& InitialInstructions) const
{
	// The Markdown lives with the feature plugin so it is maintained beside the code it describes.
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("MeshPartition"));
	if (!Plugin)
	{
		UE_LOGF(LogMeshPartitionToolset, Error, "Cannot load Mesh Partition skill: MeshPartition plugin was not found.");
		return TEXT("Mesh Partition skill unavailable: the MeshPartition plugin could not be located.");
	}

	const FString SkillsDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(Plugin->GetBaseDir(), TEXT("Skills")));
	const FString SkillPath = FPaths::Combine(SkillsDirectory, SkillFile);
	FString Prompt;
	if (!FFileHelper::LoadFileToString(Prompt, *SkillPath))
	{
		UE_LOGF(LogMeshPartitionToolset, Error, "Cannot load Mesh Partition skill from '%ls'.", *SkillPath);
		return FString::Printf(TEXT("Mesh Partition skill unavailable: could not read %s. Restore the installed skill file before proceeding."), *SkillPath);
	}

	return FString::Printf(TEXT("Source file: %s\nResolve relative Markdown links against this file's directory and read linked files from disk as needed.\n\n"), *SkillPath) + Prompt;
}
