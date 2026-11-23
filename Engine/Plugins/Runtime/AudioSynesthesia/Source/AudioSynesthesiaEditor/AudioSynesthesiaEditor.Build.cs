// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioSynesthesiaEditor : ModuleRules
{
	public AudioSynesthesiaEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"AudioAnalyzer",
				"AudioEditor",
				"AudioExtensions",
				"AudioMixerCore",
				"AudioSynesthesia",
				"Core",
				"CoreUObject",
				"Engine",
				"EditorFramework",
				"EditorStyle",
				"EditorSubsystem",
				"InputCore",
				"Slate",
				"SlateCore",
				"UnrealEd",
            }
        );

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AssetDefinition",
				"AssetRegistry",
				"AssetTools",
				"AudioMixer",
				"AudioSynesthesiaCore",
				"NonRealtimeAudioRenderer",
				"SignalProcessing"
			});
	}
}
