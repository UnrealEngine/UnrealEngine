// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class TmvMediaMp4Utils : ModuleRules
	{
		public TmvMediaMp4Utils(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"TmvMedia",
					"MP4Muxer",
					"MP4Boxes",
					"MP4Utilities",
				});

			// CQTest is a Developer module; only link it when developer/editor tools are being built
			// so that it is never pulled into shipping or game-client binaries. CQTest needs Engine.
			if (Target.bBuildEditor && Target.bBuildDeveloperTools)
			{
				PrivateDependencyModuleNames.AddRange(new string[] { "CQTest", "Engine" });
			}
		}
	}
}
