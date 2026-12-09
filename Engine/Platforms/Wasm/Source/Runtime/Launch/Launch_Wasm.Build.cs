// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class Launch_Wasm : Launch
{
	public Launch_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] { "Analytics", "AnalyticsET" });

		if (Target.Type != TargetType.Server)
		{
			// The browser's audio device (BaseWasmEngine.ini [Audio] AudioMixerModuleName)
			DynamicallyLoadedModuleNames.Add("AudioMixerWebAudio");
			// Linked only: the page bridge registers itself at engine init
			PrivateDependencyModuleNames.Add("WasmPage");
		}
	}
}
