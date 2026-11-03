// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGToolsetSkills.h"

#include "PCGEditorSubsystem.h"
#include "PCGToolset.h"
#include "PCGToolsetSettings.h"

#include "Editor.h"

FString UPCGGraphGenerationSkill::GeneratePrompt_Implementation(const FString& InitialInstructions) const
{
	const UPCGToolsetSettings* Settings = GetDefault<UPCGToolsetSettings>();
	UPCGEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UPCGEditorSubsystem>() : nullptr;
	const TArray<FString> Examples = Subsystem
		? Subsystem->FindGraphPaths(Settings->GetExamplesDirectories(), [](const FString&) { return true; })
		: TArray<FString>();
	const TArray<FString> InstantGraphs = Subsystem
		? Subsystem->FindGraphPaths(Settings->GetInstantGraphDirectories(), [](const FString&) { return true; })
		: TArray<FString>();

	FString CustomInstructions = InitialInstructions;
	CustomInstructions.ReplaceInline(TEXT("{Subgraphs}"), *FString::Join(UPCGToolset::ListAvailableSubgraphs(), TEXT(", ")));
	CustomInstructions.ReplaceInline(TEXT("{Examples}"), *FString::Join(Examples, TEXT(", ")));
	CustomInstructions.ReplaceInline(TEXT("{Instant Graphs}"), *FString::Join(InstantGraphs, TEXT(", ")));
	return CustomInstructions;
}
