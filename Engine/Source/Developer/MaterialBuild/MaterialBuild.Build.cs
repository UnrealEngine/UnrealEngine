// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
[FileSetWatch("ShaderCacheCode", "Public/**/*.h", "Public/**/*.inl", "Internal/**/*.h", "Private/*.cpp", "Private/Materials/*.h", "Private/Materials/*.cpp", "Private/MIR/*.h", "Private/MIR/*.cpp", "Private/Shader/*.cpp")]
public class MaterialBuild : ModuleRules
{
	public MaterialBuild(ReadOnlyTargetRules Target) : base(Target)
	{
		if (!Target.bBuildWithEditorOnlyData)
		{
			throw new BuildException($"Unable to instantiate {Name} module for non-editor-only-data targets.");
		}

		PublicDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"RHI",
			"RenderCore",
			"RenderAssets",
		]);

		PrivateDependencyModuleNames.AddRange([
			"DerivedDataCache",
			"ShaderCompiling",
			"TargetPlatform",
		]);

		// Loaded by name; only its virtual interface is called.
		PrivateIncludePathModuleNames.Add("DirectoryWatcher");
	}
}
