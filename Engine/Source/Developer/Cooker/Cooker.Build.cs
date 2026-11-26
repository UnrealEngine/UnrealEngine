// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class Cooker : ModuleRules
{
	public Cooker(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange([
			"AssetRegistry",
			"Core",
			"CoreUObject",
			"IoStoreUtilities",
			"SandboxFile",
		]);

		PublicIncludePathModuleNames.Add("TargetPlatform");

		PrivateDependencyModuleNames.AddRange([
			"Projects",
			"Sockets",
		]);
	}
}
