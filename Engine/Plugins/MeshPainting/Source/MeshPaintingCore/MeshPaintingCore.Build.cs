// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	/** Mesh paint core: geometry adapters, brushes, strokes and paint data operations. No interactive tools or UI. */
	public class MeshPaintingCore : ModuleRules
	{
		public MeshPaintingCore(ReadOnlyTargetRules Target) : base(Target)
		{
			// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"GeometryCore",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"RenderCore",
					"RHI",
					"MeshDescription",
					"StaticMeshDescription",
					"GeometryCollectionEngine",
					"Chaos",
					"EditorSubsystem",
					"ImageCore",
					"UnrealEd",
					"InterchangeEngine",
					"InterchangePipelines",
				}
			);

			AddEngineThirdPartyPrivateStaticDependencies(Target, "Embree");
		}
	}
}
