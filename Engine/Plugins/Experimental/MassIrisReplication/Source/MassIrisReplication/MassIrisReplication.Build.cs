// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class MassIrisReplication : ModuleRules
	{
		public MassIrisReplication(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"NetCore",
					"IrisCore",
					"MassCore",
					"MassEntity",
					"MassCommon",
					"MassNetwork",
				}
			);

			// MassSpawner / MassSimulation usage is Private/*.cpp-only - no public header
			// references types from them. Keeping them private reduces transitive includes for
			// downstream modules.
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"MassLOD",
					"MassMovement",
					"MassSpawner",
					"MassSimulation",
				}
			);

			SetupIrisSupport(Target);
		}
	}
}
