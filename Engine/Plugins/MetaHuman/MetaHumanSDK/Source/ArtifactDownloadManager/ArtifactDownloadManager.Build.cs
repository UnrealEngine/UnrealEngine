// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ArtifactDownloadManager : ModuleRules
{
	public ArtifactDownloadManager(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"EditorSubsystem",
				"Engine"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"DeveloperSettings",
				"HTTP",
				"Json",
				"OnlineSubsystem",
				"Projects",
				"UnrealEd"
			}
		);

		PrivateIncludePathModuleNames.Add("Settings");

		// sha256 of a downloaded file.
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
	}
}
