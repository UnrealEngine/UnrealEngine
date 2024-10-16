// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class RuntimeTelemetry : ModuleRules
	{
		public RuntimeTelemetry(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"Engine"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"CoreUObject",
					"Analytics",
					"StudioTelemetry"
				}
			);

			if (Target.bCompileIoStoreOnDemand && !Target.bBuildEditor)
			{
				PrivateDependencyModuleNames.Add("IoStoreOnDemand");
				PublicDefinitions.Add("USE_IOSTOREONDEMAND");
			}
		}
	}
}
