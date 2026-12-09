// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class PortableObjectFileDataSource : ModuleRules
	{
		public PortableObjectFileDataSource(ReadOnlyTargetRules Target) : base(Target)
		{
			// This module subscribes to FPackageName::OnContentPathMounted, which can be broadcast inside an AutoRTFM transaction.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

			ShortName = "POFileDataSource";

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ContentBrowserFileDataSource",
					"Localization",
				}
			);
		}
	}
}
