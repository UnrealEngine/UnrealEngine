// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class PCGEntityFrameworkInteropEditor : ModuleRules
	{
		public PCGEntityFrameworkInteropEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"CoreUObject",
					"Engine",
					"Entity",
					"EntityLevel",
					"PCG",
					"PCGEntityFrameworkInterop",
					"UnrealEd",
					"VerseNative",
				});

			// This module needs AutoRTFM so disable the auto disable since its in a plugin.
			// The call to the delegate `OnObjectModified` calls into here (FPCGEntityTracker)
			// including from closed Verse VM transactions during cooks.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
		}
	}
}
