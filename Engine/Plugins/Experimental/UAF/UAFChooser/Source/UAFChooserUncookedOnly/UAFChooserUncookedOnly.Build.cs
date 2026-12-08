// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class UAFChooserUncookedOnly : ModuleRules
	{
		public UAFChooserUncookedOnly(ReadOnlyTargetRules Target) : base(Target)
		{
			// This module subscribes to FCoreUObjectDelegates::OnAssetLoaded, which can be broadcast inside an AutoRTFM transaction.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"CoreUObject",
					"Engine",
					"Chooser",
					"ChooserEditor",
					"UAF", 
					"UAFEditor", 
					"UAFUncookedOnly",
					"UAFAnimGraph",
					"UAFAnimGraphUncookedOnly",
					"WorkspaceEditor"
				}
			);
		}
	}
}