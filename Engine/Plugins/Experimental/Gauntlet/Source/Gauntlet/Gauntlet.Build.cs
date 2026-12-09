// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class Gauntlet : ModuleRules
	{
		public Gauntlet(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine"
				});

			// Startup progress is posted as the RPC registry's listener message; the registry is compiled out of Shipping and so is the reporting
			if (Target.Configuration != UnrealTargetConfiguration.Shipping)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[] {
						"ExternalRpcRegistry",
						"HTTP",
						"Projects"
					});
				PrivateDefinitions.Add("WITH_RPC_REGISTRY=1");
			}
			else
			{
				PrivateDefinitions.Add("WITH_RPC_REGISTRY=0");
			}

			if (Target.bCompileAgainstEditor)
			{
				PublicDependencyModuleNames.AddRange(new string[]
				{
				"UnrealEd"
				});
			}

			PublicIncludePaths.AddRange(
				new string[]
				{
				}
			);
		}
	}
}