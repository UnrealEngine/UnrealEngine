// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

public class JOULEEditor : ModuleRules
{
	public JOULEEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"JOULECore",
			"JOULEViz"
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

		// The core's Internal JOULE.h (JOULE_LOG) is reached as JOULECore/Internal/JOULE/Core/JOULE.h
		PrivateIncludePaths.Add(Path.GetDirectoryName(ModuleDirectory));

		MinCpuArchX64 = MinimumCpuArchitectureX64.AVX2;
		FPSemantics = FPSemanticsMode.Precise;
		bEnableExceptions = false;
	}
}
