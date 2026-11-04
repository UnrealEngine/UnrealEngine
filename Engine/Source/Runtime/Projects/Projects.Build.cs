// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;

namespace UnrealBuildTool.Rules
{
	public class Projects : ModuleRules
	{
		public Projects(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange([
				"Core",
				"Json",
			]);

			PrivateDependencyModuleNames.Add("BuildSettings");

			// Monolithic and non-editor builds compile in the enabled/disabled plugins. Non-monolithic editor builds save them in the plugin receipt to avoid invalidating the shared build environment.
			bool bUsingTargetReceipt = ((Target.Type == TargetType.Editor) && (Target.BuildEnvironment == TargetBuildEnvironment.Shared) && (Target.LinkType != TargetLinkType.Monolithic));
			PrivateDefinitions.Add($"READ_TARGET_ENABLED_PLUGINS_FROM_RECEIPT={(bUsingTargetReceipt ? "1" : "0")}");
			bCompileAsProjectModuleForSharedMonolithic = true;

			if (bUsingTargetReceipt)
			{
				// Include DesktopPlatform to work with the target receipt which contains the enabled/disabled plugins
				PrivateDependencyModuleNames.Add("DesktopPlatform");
			}
			else
			{
				IEnumerable<string> EnablePluginStrings = Target.EnablePlugins.Order().Select(x => $"TEXT(\"{x}\")");
				IEnumerable<string> DisablePluginStrings = Target.DisablePlugins.Order().Select(x => $"TEXT(\"{x}\")");
				PrivateDefinitions.Add($"UBT_TARGET_ENABLED_PLUGINS={String.Join(", ", EnablePluginStrings)}");
				PrivateDefinitions.Add($"UBT_TARGET_DISABLED_PLUGINS={String.Join(", ", DisablePluginStrings)}");
			}

			PrivateDefinitions.Add($"LOAD_PLUGINS_FOR_TARGET_PLATFORMS={(Target.bIncludePluginsForTargetPlatforms ? "1" : "0")}");

			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
		}
	}
}
