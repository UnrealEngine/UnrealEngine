// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ArtifactDownloader : ModuleRules
{
	public ArtifactDownloader(ReadOnlyTargetRules Target) : base(Target)
	{
		// Callbacks bound to the IModularFeatures registration and unregistration events require AutoRTFM instrumentation.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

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
