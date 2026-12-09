// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
