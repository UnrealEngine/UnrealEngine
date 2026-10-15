// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class PCGEntityFrameworkInteropEditor : ModuleRules
	{
		public PCGEntityFrameworkInteropEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"CoreUObject",
					"Engine",
					"Entity",
					"EntityLevel",
					"PCG",
					"PCGEntityFrameworkInterop",
					"UnrealEd",
					"VerseNative",
				});
		}
	}
}
