// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistrySubsystem.h"
#include "Editor.h"

#include "AgentSkill.h"
#include "BPToolsetRegistry.h"
#include "Subsystems/SubsystemCollection.h"
#include "ToolsetRegistryModule.h"

TValueOrError<TObjectPtr<UToolsetRegistrySubsystem>, FString> UToolsetRegistrySubsystem::Get(
	const FString& WarningMessage)
{
	// Local function to construct error to return and optionally log a warning.
	auto MaybeWarnOnError = [&WarningMessage](const FString& ErrorMessage)
		{
			if (!WarningMessage.IsEmpty())
			{
				UE_LOG(LogToolsetRegistry, Warning, TEXT("%s: %s"), *WarningMessage, *ErrorMessage);
			}
			return MakeError(ErrorMessage);
		};

	if (!GEditor)
	{
		return MaybeWarnOnError(TEXT("Editor is not available"));
	}

	TObjectPtr<UToolsetRegistrySubsystem> ToolsetRegistrySubsystem(
		GEditor->GetEditorSubsystem<UToolsetRegistrySubsystem>());

	if (!ToolsetRegistrySubsystem)
	{
		return MaybeWarnOnError(TEXT("ToolsetRegistrySubsystem subsystem is not available"));
	}

	return MakeValue(ToolsetRegistrySubsystem);
}

void UToolsetRegistrySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UToolsetRegistry::RegisterToolsetClass(UAgentSkillToolset::StaticClass());
}

void UToolsetRegistrySubsystem::Deinitialize()
{
	UToolsetRegistry::UnregisterToolsetClass(UAgentSkillToolset::StaticClass());
	Super::Deinitialize();
}