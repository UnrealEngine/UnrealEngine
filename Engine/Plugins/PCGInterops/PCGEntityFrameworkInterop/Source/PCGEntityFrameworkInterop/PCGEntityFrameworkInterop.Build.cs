// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
					"PackedMesh",
					"PCG",
					"VerseTags",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Component",
					"EntityLevel",
					"VerseAssets",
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
						"RenderCore",
						"UnrealEd",
					});
			}
		}
	}
}
