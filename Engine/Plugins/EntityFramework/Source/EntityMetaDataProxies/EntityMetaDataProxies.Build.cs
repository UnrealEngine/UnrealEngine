// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class EntityMetaDataProxies : ModuleRules
	{
		public EntityMetaDataProxies(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"EntityMetaData",
					"MassCore",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Component", // The mesh component values the tree reads, and what Mass and physics present for them
					"Entity", // Detached Mass entities, and the loaded entities the proxies are relative to
					"MassEngine",
					"MassEntity",
					"VerseNative", // Entity's public headers expand Verse interop macros that call VERSENATIVE_API functions
				});

			SetupModulePhysicsSupport(Target);
		}
	}
}
