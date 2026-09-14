// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class RigVMDeveloper : ModuleRules
{
    public RigVMDeveloper(ReadOnlyTargetRules Target) : base(Target)
    {
	    CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

        PublicDependencyModuleNames.AddRange(
            new string[] {
                "BlueprintGraph",
                "Core",
                "CoreUObject",
                "Engine",
                "RigVM",
                "VisualGraphUtils",
				"Projects",
                "Json",
                "Scribble",
                "AssetTools",
                "AnimationCore"
            }
        );

        if (Target.bBuildEditor == true)
        {
            PrivateDependencyModuleNames.AddRange(
                new string[]
                {
					"EditorFramework",
                    "UnrealEd",
					"Slate",
					"SlateCore",
					"MessageLog",
					"GraphEditor",
					"ApplicationCore",
                }
			);

            bool bAddBlueprintEditorDependency = true;
            PublicDefinitions.Add("WITH_RIGVMLEGACYEDITOR=" + (bAddBlueprintEditorDependency ? '1' : '0'));
            if (bAddBlueprintEditorDependency)
            {
	            PrivateDependencyModuleNames.Add("Kismet");
            }
            
            PrivateIncludePathModuleNames.Add("RigVMEditor");
            DynamicallyLoadedModuleNames.Add("RigVMEditor");

            PublicIncludePathModuleNames.AddRange(
                new string[]
                {
                    "GraphEditor",
                }
            );
        }
        PrivateIncludePaths.Add(Path.Combine(EngineDirectory,"Source/ThirdParty/inja/inja-3.5.0/single_include"));
        PrivateIncludePaths.Add(Path.Combine(EngineDirectory,"Source/ThirdParty/inja/inja-3.5.0/third_party/include"));

		// Hit in a transaction during from `FCoreUObjectDelegates::OnObjectPropertyChanged`.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
	}
}
