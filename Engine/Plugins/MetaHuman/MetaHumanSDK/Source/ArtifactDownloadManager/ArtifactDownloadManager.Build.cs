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
				"CoreUObject"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"DeveloperSettings",
				"HTTP",
				"Json",
				"OnlineSubsystem",
				"Projects"
			}
		);

		PrivateIncludePathModuleNames.Add("Settings");

		// sha256 of a downloaded file.
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
	}
}
