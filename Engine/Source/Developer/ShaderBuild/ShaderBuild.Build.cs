// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
[FileSetWatch("ShaderCacheCode", "**/*.h", "**/*.cpp", "**/*.inl")]
public class ShaderBuild : ModuleRules
{
	public ShaderBuild(ReadOnlyTargetRules Target) : base(Target)
	{
		if (!Target.bBuildWithEditorOnlyData)
		{
			throw new BuildException($"Unable to instantiate {Name} module for non-editor-only-data targets.");
		}

		PrivateIncludePathModuleNames.Add("TargetPlatform");

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"DerivedDataCache",
			"RenderCore",
		});
	}
}
