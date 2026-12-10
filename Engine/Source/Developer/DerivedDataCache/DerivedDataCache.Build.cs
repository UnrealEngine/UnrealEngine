// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class DerivedDataCache : ModuleRules
{
	public DerivedDataCache(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("Core");
		
		PrivateIncludePathModuleNames.AddRange(new string[] { "Analytics" });

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		// Callbacks bound to the IModularFeatures registration and unregistration events require AutoRTFM instrumentation.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
	}
}
