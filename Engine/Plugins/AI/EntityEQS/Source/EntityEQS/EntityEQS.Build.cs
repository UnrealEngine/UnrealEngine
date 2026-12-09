// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
