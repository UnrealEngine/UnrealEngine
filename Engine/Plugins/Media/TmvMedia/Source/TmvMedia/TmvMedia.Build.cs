// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class TmvMedia : ModuleRules
	{
		public TmvMedia(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Renderer",
				});

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"ImageCore",
					"ImageWrapper",
					"Json",
					"JsonUtilities",
					"Media",
					"MediaAssets",
					"MediaUtils",
					"Projects", 
					"RHI",
					"RenderCore",
					"TmvMediaShaders",
				});
		}
	}
}
