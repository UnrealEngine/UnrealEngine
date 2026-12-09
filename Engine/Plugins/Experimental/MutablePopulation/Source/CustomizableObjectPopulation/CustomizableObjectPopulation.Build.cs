// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class CustomizableObjectPopulation : ModuleRules
{
	public CustomizableObjectPopulation(ReadOnlyTargetRules TargetRules) : base(TargetRules)
	{
		ShortName = "MuCOP";

		DefaultBuildSettings = BuildSettingsVersion.Latest;

        PrivateDependencyModuleNames.AddRange(new string[] {
            "InputCore",
            "SlateCore",
            "CoreUObject",
            "RenderCore",
            "RHI",
            "AppFramework",
            "Projects",
            "ApplicationCore",
			"ClothingSystemRuntimeCommon",
			"ClothingSystemRuntimeInterface",
        });

        PublicDependencyModuleNames.AddRange(new string[] {
            "Slate",
            "Core",
            "Engine",
			"CustomizableObject",
        });

        PrivateIncludePathModuleNames.AddRange(
        new string[] {
		});

        if (TargetRules.bBuildEditor == true)
        {
            PublicDependencyModuleNames.Add("UnrealEd");	// @todo api: Only public because of WITH_EDITOR
            PublicDependencyModuleNames.Add("DerivedDataCache");
            PublicDependencyModuleNames.Add("EditorStyle");
            PublicDependencyModuleNames.Add("MessageLog");
			PrivateIncludePathModuleNames.Add("CustomizableObjectEditor");
		}
    }
}
