// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class MassCore : ModuleRules
	{
		public MassCore(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

			// Headers live in Public/Mass/ — add to include paths so bare
			// #include "EntityHandle.h" resolves for direct consumers.
			PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "Public"));

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"TraceLog",
				}
			);

			// Text serialization of Mass expressions (ToString/FromString) is not needed in
			// Shipping — queries are always built from C++ at startup and never loaded from strings.
			PublicDefinitions.Add("WITH_MASS_EXPRESSION_SERIALIZATION=" + (Target.Configuration == UnrealTargetConfiguration.Shipping ? "0" : "1"));
		}
	}
}
