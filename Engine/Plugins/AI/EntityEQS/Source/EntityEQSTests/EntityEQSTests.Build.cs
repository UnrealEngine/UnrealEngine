// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class EntityEQSTests : ModuleRules
	{
		public EntityEQSTests(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ActorEntity",
					"AIModule",
					"Component",
					"Core",
					"CoreUObject",
					"Engine",
					"Entity",
					"EntityEQS",
					"Execution",
					"PackedMesh",
					"Solaris",
					"uLangCore",
					"VerseAssets",
					"VerseEngine",
					"VerseNative",
					"VerseSpatialMath",
					"VerseTags",
					"VerseTagsTestSuite",
				});
		}
	}
}
