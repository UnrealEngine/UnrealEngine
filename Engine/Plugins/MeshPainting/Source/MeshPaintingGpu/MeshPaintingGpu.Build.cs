// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	/** GPU paint backends for the mesh paint core. Loads at PostConfigInit because it declares global shaders. */
	public class MeshPaintingGpu : ModuleRules
	{
		public MeshPaintingGpu(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"EditorSubsystem",
					"Engine",
					"ImageCore",
					"MeshPaintingCore",
					"Projects",
					"RenderCore",
					"RHI",
					"UnrealEd",
				}
			);

			// The tests build transient meshes of their own.
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"MeshDescription",
					"StaticMeshDescription",
				}
			);
		}
	}
}
