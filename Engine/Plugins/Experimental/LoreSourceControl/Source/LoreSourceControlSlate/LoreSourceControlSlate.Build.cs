// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LoreSourceControlSlate : ModuleRules
{
	public LoreSourceControlSlate(ReadOnlyTargetRules Target) : base(Target)
	{
		// !!!
		// Don't add dependencies here that break compatibility with SlateViewer.
		
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"Core",
				"CoreUObject",
				"HTTP",
				"Json",
				"JsonUtilities",
				"InputCore",
				"Projects",
				"Slate",
				"SlateCore",
				"SourceControl",
				"ToolMenus",
				"ToolWidgets",
				"WebBrowser",
			}
		);
		
		if (Target.Type == TargetType.Editor)
		{
			RuntimeDependencies.Add("$(PluginDir)/Content/BranchExplorer/...", StagedFileType.UFS);
		}
		
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
