// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class JOULEEditor : ModuleRules
{
	public JOULEEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"JOULECore"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Slate",
			"SlateCore",
			"UnrealEd",
			"WorkspaceMenuStructure",
			"ToolMenus",
			"InputCore",
			"PropertyEditor",
			"WebBrowser",
			"DesktopPlatform"
		});

		MinCpuArchX64 = MinimumCpuArchitectureX64.AVX2;
		FPSemantics = FPSemanticsMode.Precise;
		bEnableExceptions = true;
	}
}
