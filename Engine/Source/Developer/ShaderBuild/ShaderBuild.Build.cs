// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatformGroups("Desktop")]
[FileSetWatch("ShaderCacheCode", "**/*.h", "**/*.cpp", "**/*.inl")]
public class ShaderBuild : ModuleRules
{
	public ShaderBuild(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.Add("TargetPlatform");

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"DerivedDataCache",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"RenderCore",
		});
	}
}
