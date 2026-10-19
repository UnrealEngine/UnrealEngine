// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class NetworkCacheStores : ModuleRules
{
	public NetworkCacheStores(ReadOnlyTargetRules Target) : base(Target)
	{
		if (!Target.bBuildWithEditorOnlyData)
		{
			throw new BuildException($"Unable to instantiate {Name} module for non-editor-only-data targets.");
		}

		PublicDependencyModuleNames.Add("DerivedDataCache");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"DesktopPlatform",
			"DevHttp",
			"Json",
			"SSL",
			"Zen"
		});

		PrivateIncludePathModuleNames.AddRange(new string[]
		{
			"Analytics"
		});

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}

	protected override void PrepareModuleForSelectiveTests()
	{
		Target.InnerTestTargetRules.ExclusiveTestModuleNames.Add("DerivedDataCache");
	}
}
