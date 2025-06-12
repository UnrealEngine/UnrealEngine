// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class ExternalGPUStatistics : ModuleRules
	{
		public ExternalGPUStatistics(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Engine",
					"RenderCore",
					"RHI",
					"NVML",
					"oneAPILevelZero"
				}
			);

			ShortName = "ExtGPUStats";
		}
	}
}
