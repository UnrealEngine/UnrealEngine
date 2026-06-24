// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UMG : ModuleRules
{
	public UMG(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AssetRegistry",
				"Core",
				"TraceLog",
				"CoreUObject",
				"DeveloperSettings",
				"Engine",
				"InputCore",
				"Slate",
				"SlateCore",
				"RenderCore",
				"RHI",
				"ApplicationCore"
			}
		);

		if (Target.Type != TargetType.Server)
		{
			PrivateDependencyModuleNames.Add("Renderer");
		}

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"FieldNotification",
				"HTTP",
				"MovieScene",
				"MovieSceneTracks",
				"PropertyPath",
				"TimeManagement"
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"SlateRHIRenderer",
				"ImageWrapper",
				"TargetPlatform",
			}
		);

		if (Target.Type != TargetType.Server)
		{
			DynamicallyLoadedModuleNames.AddRange(
				new string[] {
					"ImageWrapper",
				}
			);

			// Implementations depending on 'SlateRHIRenderer' should 
			// be guarded with: '#if !UE_SERVER'.
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"SlateRHIRenderer",
				}
			);
		}
	}
}
