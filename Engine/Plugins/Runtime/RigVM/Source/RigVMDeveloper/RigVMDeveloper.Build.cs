// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class RigVMDeveloper : ModuleRules
{
    public RigVMDeveloper(ReadOnlyTargetRules Target) : base(Target)
    {
        PublicDependencyModuleNames.AddRange(
            new string[] {
                "Core",
                "CoreUObject",
                "Engine",
                "RigVM",
                "VisualGraphUtils",
                "KismetCompiler",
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
					"BlueprintGraph",
					"GraphEditor",
                }
			);

            bool bAddBlueprintEditorDependency = true;
            PublicDefinitions.Add("WITH_RIGVMLEGACYEDITOR=" + (bAddBlueprintEditorDependency ? '1' : '0'));
            if (bAddBlueprintEditorDependency)
            {
	            PrivateDependencyModuleNames.Add("Kismet");
            }
            else
            {
	            PrivateDependencyModuleNames.AddRange(new string[]
	            {
		            "ApplicationCore",
		            "FieldNotification",
		            "InputCore",
		            "Json",
		            "JsonUtilities",
		            "ToolWidgets",
		            "TraceLog",
		            "WorkspaceMenuStructure"
	            });
            }
            
            PrivateIncludePathModuleNames.Add("RigVMEditor");
            DynamicallyLoadedModuleNames.Add("RigVMEditor");
        }
    }
}
