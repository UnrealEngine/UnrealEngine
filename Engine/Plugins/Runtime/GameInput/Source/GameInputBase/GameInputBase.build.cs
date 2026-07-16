// Copyright Epic Games, Inc. All Rights Reserved.

using System.Linq;

namespace UnrealBuildTool.Rules
{
	public class GameInputBase : ModuleRules
	{
		/**
		 * True if this target supports the use of NuGet version of the Game Input library.
		 * Some platforms may only support the GDK version of the header file right now.
		 */
		protected virtual bool bSupportsNuGetLibrary => Target.Platform.IsInGroup(UnrealPlatformGroup.Windows);

		/**
		 * True on platforms which support Haptics through game input.
		 */
		protected virtual bool bSupportsHapticDevices => true;


		public GameInputBase(ReadOnlyTargetRules Target) : base(Target)
		{
			// Enable truncation warnings in this plugin
			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

			// Uncomment this line to make for easier debugging
			//OptimizeCode = CodeOptimization.Never;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"ApplicationCore",
					"SlateCore",
					"Slate",
					"Engine",
					"InputCore",
					"InputDevice",				
					"CoreUObject",
					"DeveloperSettings",
					// AudioExtensions is always a public dep because UGameInputHapticEndpointSettings (UCLASS)
					// must not be inside preprocessor blocks per UHT requirements.
					"AudioExtensions",
				}
			);
			
			PublicDefinitions.Add("UE_GAME_INPUT_SUPPORTS_HAPTICS=" + (bSupportsHapticDevices ? "1" : "0"));

			// GameInputUtilities owns GameInputBaseIncludes.h and lives under ThirdParty/Microsoft, so it is only
			// referenceable on Microsoft platforms. This module is platform-gated to Microsoft platforms via the
			// PlatformAllowList in GameInput.uplugin (and its platform extensions), so the dependency is always valid.
			PublicDependencyModuleNames.Add("GameInputUtilities");

			if (bSupportsNuGetLibrary)
			{
				PublicDependencyModuleNames.Add("GameInputLibrary");
			}

			// WASAPI and audio mixer dependencies for haptic audio support
			if (bSupportsHapticDevices)
			{
				PrivateDependencyModuleNames.AddRange(new string[] { "AudioMixerCore", "AudioMixer" });

				if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
				{
					// FScopedCoInitialize lives here; also provides a shared MM device enumeration surface.
					PrivateDependencyModuleNames.Add("WindowsMMDeviceEnumeration");

					// WASAPI / MMDevice API linkage. combaseapi (CoCreateInstance, CoTaskMemFree) and
					// audioclient come from the Windows SDK implicit libs, but mmdevapi.lib exposes
					// MMDeviceEnumerator's CLSID and IMMDevice vtable — link it explicitly.
					PublicSystemLibraries.AddRange(new string[] { "mmdevapi.lib", "Avrt.lib" });
				}
			}
		}
	}
}
