// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class ApvMedia : ModuleRules
	{
		public ApvMedia(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"DeveloperSettings",
					"Engine",
					"Media",
					"Projects", 
					"RHI",
					"RenderCore",
					"Renderer",
					"TmvMedia",
				});
			
			// Todo: other platforms
			if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				PrivateDependencyModuleNames.Add("UEOpenAPV");
			}
		}
	}
}
