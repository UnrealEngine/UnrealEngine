// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class EntityEQS : ModuleRules
	{
		public EntityEQS(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"AIModule",
					"Core",
					"CoreUObject",
					"Engine",
					"VerseTags",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Chaos",
					"Component",
					"Entity",
					"EntityRegistry",
					"PhysicsCore",
					"Solaris",
					"uLangCore",
					"VerseEngine",
					"VerseNative",
					"VersePerception",
					"VerseSpatialMath",
				});
		}
	}
}
