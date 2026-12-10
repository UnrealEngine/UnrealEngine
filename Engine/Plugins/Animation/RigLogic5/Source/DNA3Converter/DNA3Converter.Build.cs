// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	// The legacy DNA's conversion to DNA3, Win64 alone: DNA3Tools and the DNACalib2 and GeneSplicer libraries it reads
	// are built for that editor alone.
	public class DNA3Converter : ModuleRules
	{
		public DNA3Converter(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"UnrealEd",
					"EditorSubsystem",
					"AsyncFunctionResult",
					"DNA3Module",
					"DNA3Editor"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry",
					"AssetTools",
					"Slate",
					"SlateCore",
					"ToolMenus",
					"ContentBrowser",
					"SourceControl",
					"RigLogicLib",
					"RigLogicModule",
					"DNA3Lib",
					"DNA3ToolsLib"
				}
			);
		}
	}
}
