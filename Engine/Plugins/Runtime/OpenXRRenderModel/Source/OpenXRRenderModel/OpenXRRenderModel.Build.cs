// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class OpenXRRenderModel : ModuleRules
	{
		public OpenXRRenderModel(ReadOnlyTargetRules Target)
			: base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"HeadMountedDisplay",
					"XRBase",
					"OpenXRHMD",
					"MeshDescription",
					"StaticMeshDescription",
					"GLTFCore",       // Parses XR_EXT_render_model GLB buffers (FFileReader::ReadFromBuffer).
					"ImageWrapper",   // Decodes embedded glTF base-color textures (PNG/JPEG) -> UTexture2D.
				}
			);

			AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenXR");
		}
	}
}
