// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class Text3DEditor : ModuleRules
{
	public Text3DEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		bRequiresPlatformSDK = true;
		
		PrivateDependencyModuleNames.AddRange(new string[] {
			"AssetDefinition",
			"Core",
			"CoreUObject",
			"DeveloperSettings",
			"EditorFramework",
			"EditorSubsystem",
			"Engine",
			"FreeType2",
			"InputCore",
			"Projects",
			"PropertyEditor",
			"SlateCore",
			"Slate",
			"Text3D",
			"ToolMenus",
			"UnrealEd",
		});

		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
		{
			PublicSystemLibraries.Add("dwrite.lib");
		}

		// Needed for FreeType/Font functionality
		AddEngineThirdPartyPrivateStaticDependencies(Target,
			"zlib",
			"UElibPNG"
		);

		if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			PublicFrameworks.AddRange(new string[] { "Foundation", "CoreText", "ApplicationServices"});
		}
	}
}
