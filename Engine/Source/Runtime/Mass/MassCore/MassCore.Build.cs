// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MassCore : ModuleRules
	{
		public MassCore(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"TraceLog",
				}
			);

			if (Target.Configuration != UnrealTargetConfiguration.Shipping
				&& Target.Configuration != UnrealTargetConfiguration.Test)
			{
				// @todo: the dependency to be removed in near future.
				PrivateDependencyModuleNames.Add("AITestSuite");
			}
		}
	}
}
