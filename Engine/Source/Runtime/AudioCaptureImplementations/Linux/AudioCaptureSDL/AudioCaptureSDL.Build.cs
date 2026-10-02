// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioCaptureSDL : ModuleRules
{
	public AudioCaptureSDL(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"AudioCaptureCore"
			}
		);

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Linux) && Target.Type != TargetType.Server)
		{
			PrivateDependencyModuleNames.Add("ApplicationCore");
			AddEngineThirdPartyPrivateStaticDependencies(Target, "SDL3");
			PublicDefinitions.Add("WITH_AUDIOCAPTURE_SDL=1");
			PublicDefinitions.Add("WITH_AUDIOCAPTURE=1");
		}
		else
		{
			PublicDefinitions.Add("WITH_AUDIOCAPTURE_SDL=0");
		}
	}
}
