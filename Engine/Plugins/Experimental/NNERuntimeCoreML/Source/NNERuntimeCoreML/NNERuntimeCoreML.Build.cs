// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NNERuntimeCoreML : ModuleRules
{
	public NNERuntimeCoreML( ReadOnlyTargetRules Target ) : base( Target )
	{
		bRequiresPlatformSDK = true;
		
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"NNE",
			"NNERuntimeCoreMLUtils",
			"Projects"
		});

		if (Target.Platform == UnrealTargetPlatform.Mac || 
			Target.Platform == UnrealTargetPlatform.IOS ||
			Target.Type == TargetType.Editor)
		{
			PublicDefinitions.Add("WITH_NNE_RUNTIME_COREML");
		}
		
		if (Target.Platform == UnrealTargetPlatform.Mac ||
			Target.Platform == UnrealTargetPlatform.IOS)
		{
			PublicFrameworks.AddRange(new string[] { "CoreML" });
		}
	}
}
