// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class OpenXRValveIndexController : ModuleRules
	{
		public OpenXRValveIndexController(ReadOnlyTargetRules Target)
			: base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"InputCore",
					"OpenXRHMD",
				}
			);

			AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenXR");
		}
	}
}
