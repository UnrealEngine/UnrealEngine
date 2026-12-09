// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class PackedMeshTestSuite : ModuleRules
	{
		public PackedMeshTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				[
					"AssetRegistry",
					"Component",
					"Core",
					"CoreUObject",
					"Engine",
					"Entity",
					"EntityLevel",
					"EntityTestSuite",
					"Execution",
					"PackedMesh",
					"PhysicsCore",
					"RenderCore",
					"RHI",
					"VerseAssets",
					"VerseNative",
				]);

			if (Target.bBuildEditor == true)
			{
				PrivateDependencyModuleNames.AddRange(
					[
						"UnrealEd",
					]);
			}

			// Same as EntityTestSuite: the packed mesh specs must be able to run under AutoRTFM.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

			SetupModulePhysicsSupport(Target);
		}
	}
}
