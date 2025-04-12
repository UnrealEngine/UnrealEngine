// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class MetaHumanLiveLinkAPIExamples : ModuleRules
{
	public MetaHumanLiveLinkAPIExamples(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
	
		PublicDependencyModuleNames.AddRange(new string[] {
		});
			
		PrivateDependencyModuleNames.AddRange(new string[] {
			"AudioPlatformConfiguration",
			"Engine",
			"Core",
			"CoreUObject",
			"SlateCore",
			"Slate",
			"Sockets",
			"Networking",
			"LiveLinkInterface",
			"MetaHumanCoreTech",
			"MetaHumanCoreTechLib",
			"MetaHumanPipelineCore",
			"MetaHumanCaptureData",
			"MetaHumanLocalLiveLinkSource",
			"MetaHumanLiveLinkSource",
		});
	}
}
