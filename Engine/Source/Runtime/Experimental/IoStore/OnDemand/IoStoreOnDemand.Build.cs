// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class IoStoreOnDemand : ModuleRules
{
	public IoStoreOnDemand(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.Add("PlatformWriteMonitor");
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Analytics",
				"Core",
				"CoreUObject",
				"DownlinkBandwidthManager",
				"IndexedCacheStorage",
				"IoStoreHttpClient",
				"IoStoreOnDemandCore",
				"Json",
				"TraceLog"
			}
		);

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error; 

		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Desktop) &&
			(Target.Type == TargetType.Editor || Target.Type == TargetType.Program))
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "S3Client", "RSA" });
		}

		if (Target.Configuration != UnrealTargetConfiguration.Shipping && Target.Type != TargetType.Program)
		{
			DynamicallyLoadedModuleNames.Add("IoStoreOnDemandDebug");
		}
	}
}
