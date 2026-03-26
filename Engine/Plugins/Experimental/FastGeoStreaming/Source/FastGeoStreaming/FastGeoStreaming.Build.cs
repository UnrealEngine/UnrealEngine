// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class FastGeoStreaming : ModuleRules
	{
		public FastGeoStreaming(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateIncludePaths.Add(System.IO.Path.Combine(EngineDirectory, "Source/Runtime/Engine/Internal"));

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"NavigationSystem",
					"Chaos",
					"PhysicsCore",
					"RenderCore",
					"RHI",
					"TraceLog"
				}
			);

			if (Target.bBuildEditor == true)
			{
				PrivateDependencyModuleNames.Add("UnrealEd");
			}
		}
	}
}