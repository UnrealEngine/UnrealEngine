// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class IoStoreOnDemandUtilities : ModuleRules
{
	public IoStoreOnDemandUtilities(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"IoStoreOnDemand",
				"IoStoreOnDemandCore",
				"IoStoreHttpClient",
				"IoStoreProxy",
				"Json",
				"TraceLog"
			}
		);

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error; 

		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Desktop) &&
			(Target.Type == TargetType.Editor || Target.Type == TargetType.Program))
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"RSA", 
					"S3Client", 
					"SSL"
				}
			);
		}
	}
}
