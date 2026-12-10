// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;

namespace UnrealBuildTool.Rules
{
	public class GameInputBase : ModuleRules
	{		
		/**
		 * No longer read. Haptic audio is always compiled in, and it is enabled at runtime when the GameInput
		 * runtime implements the "v3" interface (see GameInputHaptics.h in GameInputUtilities).
		 */
		[Obsolete("Deprecated in UE 6.0; haptic support is detected at runtime and this property is ignored.")]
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
					// AudioExtensions is a public dep because UGameInputHapticEndpointSettings (UCLASS)
					// derives from UAudioEndpointSettingsBase.
					"AudioExtensions",
				}
			);

			// GameInputUtilities owns GameInputBaseIncludes.h and lives under ThirdParty/Microsoft, so it is only
			// referenceable on Microsoft platforms. This module is platform-gated to Microsoft platforms via the
			// PlatformAllowList in GameInput.uplugin (and its platform extensions), so the dependency is always valid.
			PublicDependencyModuleNames.Add("GameInputUtilities");
			PublicDependencyModuleNames.Add("GameInputLibrary");

			// WASAPI and audio mixer dependencies for haptic audio. WindowsMMDeviceEnumeration provides
			// FScopedCoInitialize, which is a no-op off Windows; the WASAPI audio mixer on other platforms depends on it the same way.
			PrivateDependencyModuleNames.AddRange(new string[] { "AudioMixerCore", "AudioMixer", "WindowsMMDeviceEnumeration" });

			if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
			{
				// WASAPI / MMDevice API linkage. combaseapi (CoCreateInstance, CoTaskMemFree) and
				// audioclient come from the Windows SDK implicit libs, but mmdevapi.lib exposes
				// MMDeviceEnumerator's CLSID and IMMDevice vtable, so link it explicitly.
				PublicSystemLibraries.AddRange(new string[] { "mmdevapi.lib", "Avrt.lib" });
			}
		}
	}
}
