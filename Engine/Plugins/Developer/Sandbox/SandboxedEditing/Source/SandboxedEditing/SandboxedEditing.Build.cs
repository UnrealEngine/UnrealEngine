// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class SandboxedEditing : ModuleRules
	{
		public SandboxedEditing(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",  
				}
			);
			
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"FileSandboxCore",
					"FileSandboxUI",
					"InputCore",
					"Slate", 
					"SlateCore", 
					"ToolMenus", 
					"ToolWidgets", 
					"WorkspaceMenuStructure",
				}
			);
		}
	}
}
