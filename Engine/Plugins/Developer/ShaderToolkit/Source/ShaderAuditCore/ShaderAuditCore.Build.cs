// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ShaderAuditCore : ModuleRules
{
	public ShaderAuditCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateIncludePathModuleNames.Add("TargetPlatform");

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"DesktopPlatform",
				"InputCore",
				"IoStoreUtilities",
				"RenderCore",
				"RHI",
				"Slate",
				"SlateCore",
				"ToolWidgets",
				"TreeMap",
				"xxhash",
				"Zen",
			}
		);
	}
}
