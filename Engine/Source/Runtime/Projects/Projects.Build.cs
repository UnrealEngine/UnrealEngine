// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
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
				// Without this module's source an installed engine uses the precompiled library, which holds the engine target's plugin lists
				if (bUsePrecompiled && Target.LinkType == TargetLinkType.Monolithic && Target.ProjectFile != null && (Target.EnablePlugins.Count > 0 || Target.DisablePlugins.Count > 0) && !Directory.EnumerateFiles(ModuleDirectory, "*.cpp", SearchOption.AllDirectories).Any())
				{
					throw new BuildException($"{Target.Name} sets EnablePlugins or DisablePlugins, which need the Projects module compiled for this target, but its source is not installed ({ModuleDirectory}). Install the engine source, or remove EnablePlugins and DisablePlugins from the target and set each plugin's \"Enabled\" value in {Target.ProjectFile}.");
				}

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
