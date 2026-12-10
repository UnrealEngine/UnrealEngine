// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Specialized filters with more complex logic that aren't typically reusable.
	/// </summary>
	internal static class SpecializedFilters
	{
		/// <summary>
		/// Specialized filter to enforce Android as an excluded platform, at a specific toolchain version.
		/// </summary>
		/// <param name="context">The context in which to evaluate the applicability of the filter.</param>
		/// <returns>True if the ApplyWarnings will apply, false otherwise.</returns>
		[ApplyWarningsFilterDelegate(nameof(AndroidNDKR28ToolChainVersionExclusion))]
		internal static bool AndroidNDKR28ToolChainVersionExclusion(CompilerWarningsToolChainContext context)
		{
			if (context._toolChainVersion == null)
			{
				return false;
			}

			bool versionMin = context._toolChainVersion >= new VersionNumber(19);
			bool isExcludedVersion = context._toolChainVersion == new VersionNumber(19, 0, 0);
			bool isAndroidClang19 = isExcludedVersion && context._compileEnvironment.Platform == UnrealTargetPlatform.Android;

			return versionMin && !isAndroidClang19;
		}
	}
}
