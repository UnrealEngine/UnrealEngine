// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ChangelistReview : ModuleRules
{
	public ChangelistReview(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Engine",
				"CoreUObject",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"SlateCore",
				"Slate",
				"EditorFramework",
				"PropertyEditor",
				"UnrealEd",
				"Kismet",
				"BlueprintGraph",
				"EditorStyle",
				"ToolMenus",
				"SourceControl",
				"SourceControlWindows",
				"InputCore",
				"HTTP",
				"Json"
			}
		);

		AddEngineThirdPartyPrivateStaticDependencies(Target, "Perforce");

		if (Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Mac)
		{
			AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
			AddEngineThirdPartyPrivateStaticDependencies(Target, "zlib");
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			// The Perforce libraries resolve their OpenSSL symbols at load time rather than linking the engine's.
			bIgnoreUnresolvedSymbols = true;
		}
	}
}