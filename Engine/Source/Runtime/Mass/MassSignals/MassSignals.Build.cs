// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MassSignals : ModuleRules
	{
		public MassSignals(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

			PublicDependencyModuleNames.AddRange([
				"Core",
				"CoreUObject",
				"Engine",
				"MassCore",
				"MassEntity",
			]);

			if (Target.bBuildEditor || Target.bCompileAgainstEditor)
			{
				PrivateIncludePathModuleNames.AddRange([
					"UnrealEd",
				]);
			}
		}
	}
}
