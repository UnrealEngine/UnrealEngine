// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ShaderAuditViewer : ModuleRules
{
	public ShaderAuditViewer(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.Add("Launch");

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"Core",
				"MainLoop",
				"CoreUObject",
				"DesktopPlatform",
				"InputCore",
				"Projects",
				"IoStoreUtilities",
				"RenderCore",
				"ShaderAuditCore",
				"Slate",
				"SlateCore",
				"StandaloneRenderer",
				"TargetPlatform",
				"TreeMap",
				"ToolWidgets",
			}
		);

		if (Target.Configuration != UnrealTargetConfiguration.Shipping)
		{
			PrivateIncludePathModuleNames.AddRange(
				new string[] {
					"SlateReflector",
				}
			);

			DynamicallyLoadedModuleNames.AddRange(
				new string[] {
					"SlateReflector",
				}
			);
		}

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Linux))
		{
			PrivateDependencyModuleNames.Add("UnixCommonStartup");
		}
	}
}
