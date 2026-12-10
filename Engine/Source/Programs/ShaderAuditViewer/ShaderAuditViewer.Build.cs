// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ShaderAuditViewer : ModuleRules
{
	public ShaderAuditViewer(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.Add("Launch");

		// The Mac entry point includes MacProgramDelegate.h, which needs the Cocoa headers of the platform SDK.
		bRequiresPlatformSDK = true;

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
