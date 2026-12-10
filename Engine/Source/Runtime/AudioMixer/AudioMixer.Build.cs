// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class AudioMixer : ModuleRules
	{
		public AudioMixer(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateIncludePathModuleNames.Add("TargetPlatform");
			PublicIncludePathModuleNames.Add("TargetPlatform");

			PublicIncludePathModuleNames.Add("Engine");

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"AudioLinkEngine",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Engine",
					"AudioMixerCore",
					"SignalProcessing",
					"AudioPlatformConfiguration",
					"SoundFieldRendering",
					"AudioExtensions",
					"AudioLinkCore",
					"HeadMountedDisplay",
					"TraceLog"
				}
			);

			// NonRealtimeAudioRenderer is an IAudioDeviceModule that is loaded by name
			// (see FAudioDeviceManager). AudioMixer has no link-time dependency on it, so
			// it is dynamically loaded rather than linked, to avoid a circular reference.
			DynamicallyLoadedModuleNames.Add("NonRealtimeAudioRenderer");

			AddEngineThirdPartyPrivateStaticDependencies(Target,
					"UEOgg",
					"Vorbis",
					"VorbisFile",
					"libOpus",
					"UELibSampleRate"
					);

			// SoundFileIO (Private/SoundFileIO) loads libsndfile at runtime for editor audio import and Waveform Editor export.
			// The WITH_SNDFILE_IO gate and the libsndfile dependency live with the implementation here; it is public so
			// dependents that drive import (AudioEditor's factories, Interchange) inherit it instead of redeclaring it.
			if (Target.bBuildEditor || Target.Type == TargetType.Program)
			{
				if (Target.IsInPlatformGroup(UnrealPlatformGroup.Windows))
				{
					string PlatformName = "Win64";
					if (Target.Architecture == UnrealArch.Arm64)
					{
						PlatformName += "/arm64";
					}

					RuntimeDependencies.Add("$(EngineDir)/Binaries/ThirdParty/libsndfile/" + PlatformName + "/libsndfile-1.dll");

					if (Target.Architecture == UnrealArch.Arm64)
					{
						// NOTE: The mpg123 licence terms make it safer to ship as a DLL than to static-link into libsndfile.
						RuntimeDependencies.Add("$(EngineDir)/Binaries/ThirdParty/libsndfile/" + PlatformName + "/mpg123.dll");
					}

					PublicDefinitions.Add("WITH_SNDFILE_IO=1");
				}
				else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Apple))
				{
					RuntimeDependencies.Add(Target.UEThirdPartyBinariesDirectory + "libsndfile/Mac/libsndfile.1.dylib");
					PublicDefinitions.Add("WITH_SNDFILE_IO=1");
				}
				else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Linux))
				{
					RuntimeDependencies.Add(Target.UEThirdPartyBinariesDirectory + "libsndfile/Linux/libsndfile.so.1");
					PublicDefinitions.Add("WITH_SNDFILE_IO=1");
				}
				else
				{
					PublicDefinitions.Add("WITH_SNDFILE_IO=0");
				}
			}
			else
			{
				PublicDefinitions.Add("WITH_SNDFILE_IO=0");
			}

		}
	}
}
