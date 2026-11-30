// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class CurveEditor : ModuleRules
{
	public CurveEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// FModifyCurveObjectDetector subscribes to FCoreUObjectDelegates::OnObjectModified,
		// which can broadcast inside AutoRTFM transactions.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
                "ApplicationCore",
                "AppFramework",
                "Core",
				"CoreUObject",
				"EditorFramework",
				"Engine",
                "InputCore",
				"PropertyEditor",
				"Slate",
				"SlateCore",
				"TimeManagement",
				"UMG",
				"ToolMenus",
				"TraceLog"
			}
		);

        PublicDependencyModuleNames.AddRange(
	        new string[]
	        {
		        "SequencerWidgets"
	        }
	    );
	}
}
