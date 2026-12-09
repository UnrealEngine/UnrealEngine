// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"

namespace UE::AgentCapability
{
	constexpr int32 MaximumCapabilityCount = 1000;

	enum class ECapabilityType : uint8
	{
		Plugin,
		Skill,
		Agent,
		WorkspaceInstructions,
	};

	enum class EManifestStatus : uint8
	{
		Invalid,
		Unselected,
		Selected,
	};

	struct FManifestSummary
	{
		FString Source;
		FString FilePath;
		FString PluginName;
		EManifestStatus Status = EManifestStatus::Invalid;
	};

	struct FCapabilitySummary
	{
		FString Id;
		FString Reference;
		FString Description;
	};

	struct FDirectoryPreview
	{
		bool bDirectoryExists = false;
		TArray<FManifestSummary> Manifests;
		FString PluginName;
		FString PluginDescription;
		FString SkillsDirectory;
		FString AgentsDirectory;
		TArray<FCapabilitySummary> Skills;
		TArray<FCapabilitySummary> Agents;
		TArray<FString> Warnings;
	};

	/**
	 * Settings for BuildCapabilityListing and BuildCapabilityDetails.
	 * Normalize AgentPluginDirectories with NormalizeAgentPluginDirectories and WorkingDirectory with NormalizeDirectory before use.
	 */
	struct FDiscoverySettings
	{
		TArray<FString> AgentPluginDirectories;
		FString WorkingDirectory;
	};

	struct FCapability
	{
		FString Id;
		ECapabilityType Type = ECapabilityType::Skill;
		FString Reference;
		FString Description;
		FString Instructions;
		FString SourceDirectory;
		FString SourceFile;
	};

	struct FCapabilityListResult
	{
		TArray<FCapability> Capabilities;
		TArray<FString> Warnings;
	};

	struct FCapabilityDetailsResult
	{
		TMap<FString, FCapability> Capabilities;
		TArray<FString> Warnings;
	};

	/** Copied enabled-plugin identity; BaseDirectory may be remapped without changing Name. */
	struct FPluginSkillSource
	{
		FString Name;
		FString BaseDirectory;
	};

	struct FPluginSkillScanResult : FCapabilityListResult
	{
		/** A root could not be enumerated, discovery stopped at a budget, or the scan was canceled. Individual invalid bundles only produce warnings. */
		bool bIncomplete = false;
	};

	/** Reads complete bodies once. Case-colliding identities are excluded. Cancellation discards all records; limits produce a deterministic bounded subset. */
	AGENTCAPABILITY_API FPluginSkillScanResult ScanPluginSkills(TArray<FPluginSkillSource> Sources, TFunction<bool()>&& IsCanceled = {});

	AGENTCAPABILITY_API FString NormalizeDirectory(const FString& Directory);
	AGENTCAPABILITY_API TArray<FString> NormalizeAgentPluginDirectories(const TArray<FString>& AgentPluginDirectories);
	AGENTCAPABILITY_API FCapabilityListResult BuildCapabilityListing(const FDiscoverySettings& Settings, TFunction<bool()>&& IsCanceled);
	AGENTCAPABILITY_API FCapabilityDetailsResult BuildCapabilityDetails(const FDiscoverySettings& Settings, const TArray<FString>& CapabilityIds, TFunction<bool()>&& IsCanceled);
	AGENTCAPABILITY_API FDirectoryPreview PreviewAgentPluginDirectory(const FString& AgentPluginDirectory, TFunction<bool()>&& IsCanceled = {});
}
