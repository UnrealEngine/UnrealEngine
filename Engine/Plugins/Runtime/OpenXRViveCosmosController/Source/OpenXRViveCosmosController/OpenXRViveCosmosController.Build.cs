// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class OpenXRViveCosmosController : ModuleRules
	{
		public OpenXRViveCosmosController(ReadOnlyTargetRules Target)
			: base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"HeadMountedDisplay",
					"InputCore",
					"OpenXRHMD",
				}
			);

			AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenXR");
		}
	}
}
