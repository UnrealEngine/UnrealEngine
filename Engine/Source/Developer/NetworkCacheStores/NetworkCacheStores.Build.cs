// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class NetworkCacheStores : ModuleRules
{
	public NetworkCacheStores(ReadOnlyTargetRules Target) : base(Target)
	{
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
