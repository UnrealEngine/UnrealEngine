// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class FileSandboxCore : ModuleRules
	{
		public FileSandboxCore(ReadOnlyTargetRules Target) : base(Target)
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
					"DirectoryWatcher",
					"Engine",
					"Json",
					"JsonUtilities", 
					"RenderCore",
					"SourceControl", 
				});

			if (Target.bUsesSlate)
			{
				PrivateDependencyModuleNames.AddRange(new string[]
				{
					"SlateCore" // Needed for source control proxy returning SNullWidget::NullWidget
				});
			}

			if (Target.bBuildEditor)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[]
					{
						"EngineSettings",
						"UnrealEd"
					}
				);
			}
		}
	}
}
