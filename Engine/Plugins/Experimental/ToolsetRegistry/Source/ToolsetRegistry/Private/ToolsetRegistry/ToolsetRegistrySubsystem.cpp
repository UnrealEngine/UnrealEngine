// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"

#include "Engine/Engine.h"
#include "Subsystems/SubsystemCollection.h"
#include "UObject/UObjectGlobals.h"

#include "ToolsetRegistry/AgentSkill.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

TValueOrError<TObjectPtr<UToolsetRegistrySubsystem>, FString> UToolsetRegistrySubsystem::Get(
	const FString& WarningMessage)
{
	// Local function to construct error to return and optionally log a warning.
	auto MaybeWarnOnError = [&WarningMessage](const FString& ErrorMessage)
		{
			if (!WarningMessage.IsEmpty())
			{
				UE_LOGF(LogToolsetRegistry, Warning, "%ls: %ls", *WarningMessage, *ErrorMessage);
			}
			return MakeError(ErrorMessage);
		};

	if (!GEngine)
	{
		return MaybeWarnOnError(TEXT("Engine is not available"));
	}

	TObjectPtr<UToolsetRegistrySubsystem> ToolsetRegistrySubsystem(
		GEngine->GetEngineSubsystem<UToolsetRegistrySubsystem>());

	if (!ToolsetRegistrySubsystem)
	{
		return MaybeWarnOnError(TEXT("ToolsetRegistrySubsystem subsystem is not available"));
	}

	return MakeValue(ToolsetRegistrySubsystem);
}

void UToolsetRegistrySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	const UToolsetRegistrySettings* Settings = GetDefault<UToolsetRegistrySettings>();
	ToolsetRegistry = UE::ToolsetRegistry::FToolsetRegistry(
		Settings->BlockedNames,
		Settings->AllowedNames);
	// In editor this registers UAgentSkillToolset via the live class-walking path; in cooked
	// the body is compiled out (see UToolsetRegistry::RegisterToolsetClass) and the no-op is
	// intentional. Cooked-build toolsets register from their own plugin module by deriving
	// from FToolsetRegistryPluginModule.
	UToolsetRegistry::RegisterToolsetClass(UAgentSkillToolset::StaticClass());
}

void UToolsetRegistrySubsystem::Deinitialize()
{
	UToolsetRegistry::UnregisterToolsetClass(UAgentSkillToolset::StaticClass());
	Super::Deinitialize();
}
