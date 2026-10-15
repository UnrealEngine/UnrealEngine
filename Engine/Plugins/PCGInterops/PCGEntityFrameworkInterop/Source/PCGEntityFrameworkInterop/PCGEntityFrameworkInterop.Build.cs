// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class PCGEntityFrameworkInterop : ModuleRules
	{
		public PCGEntityFrameworkInterop(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"Entity",
					"PCG",
					"VerseTags",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Component",
					"EntityLevel",
					"VerseEngine",
					"VerseNative",
				});

			if (Target.bBuildEditor == true)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[]
					{
						"AssetRegistry",
						"EntityEditor",
					});
			}
		}
	}
}
