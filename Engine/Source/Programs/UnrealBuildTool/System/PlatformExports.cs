// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// General platform support functions, exported for UAT
	/// </summary>
	public static class PlatformExports
	{
		/// <summary>
		/// Checks whether the given platform is available
		/// </summary>
		/// <param name="platform">Platform to check</param>
		/// <returns>True if the platform is available, false otherwise</returns>
		public static bool IsPlatformAvailable(UnrealTargetPlatform platform)
		{
			return UEBuildPlatform.IsPlatformAvailable(platform);
		}

		/// <summary>
		/// Gets a list of the registered platforms
		/// </summary>
		/// <returns>List of platforms</returns>
		public static IEnumerable<UnrealTargetPlatform> GetRegisteredPlatforms()
		{
			return UEBuildPlatform.GetRegisteredPlatforms();
		}

		/// <summary>
		/// Checks whether the given project has a default build configuration
		/// </summary>
		/// <param name="projectFile">The project file</param>
		/// <param name="platform">Platform to check settings for</param>
		/// <returns>True if the project uses the default build configuration</returns>
		public static bool HasDefaultBuildConfig(FileReference projectFile, UnrealTargetPlatform platform)
		{
			UEBuildPlatform.TryGetBuildPlatform(platform, out UEBuildPlatform? buildPlat);
			return (buildPlat == null) || buildPlat.HasDefaultBuildConfig(platform, projectFile.Directory);
		}

		/// <summary>
		/// Checks whether the given project requires a build because of platform needs
		/// </summary>
		/// <param name="projectFile">The project file</param>
		/// <param name="platform">Platform to check settings for</param>
		/// <returns>True if the project requires a build for the platform</returns>
		public static bool RequiresBuild(FileReference projectFile, UnrealTargetPlatform platform)
		{
			UEBuildPlatform.TryGetBuildPlatform(platform, out UEBuildPlatform? buildPlat);
			return buildPlat?.RequiresBuild(platform, projectFile.Directory) == true;
		}

		/// <summary>
		/// Returns an array of all platform folder names
		/// </summary>
		/// <returns>All platform folder names</returns>
		public static string[] GetPlatformFolderNames()
		{
			return UEBuildPlatform.GetPlatformFolderNames();
		}

		/// <summary>
		/// Returns an array of all platform folder names
		/// </summary>
		/// <param name="platform">The platform to get the included folder names for</param>
		/// <returns>All platform folder names</returns>
		public static string[] GetIncludedFolderNames(UnrealTargetPlatform platform)
		{
			UEBuildPlatform buildPlatform = UEBuildPlatform.GetBuildPlatform(platform);
			return [.. buildPlatform.GetIncludedFolderNames()];
		}

		/// <summary>
		/// Returns all the excluded folder names for a given platform
		/// </summary>
		/// <param name="platform">The platform to get the excluded folder names for</param>
		/// <returns>Array of folder names</returns>
		public static string[] GetExcludedFolderNames(UnrealTargetPlatform platform)
		{
			UEBuildPlatform buildPlatform = UEBuildPlatform.GetBuildPlatform(platform);
			return [.. buildPlatform.GetExcludedFolderNames()];
		}

		/// <summary>
		/// Check whether the given platform supports XGE
		/// </summary>
		/// <param name="platform">Platform to check</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if the platform supports XGE</returns>
		public static bool CanUseXGE(UnrealTargetPlatform platform, ILogger logger)
		{
			return UEBuildPlatform.IsPlatformAvailable(platform) && UEBuildPlatform.GetBuildPlatform(platform).CanUseXGE() && XGE.IsAvailable(logger);
		}

		/// <summary>
		/// Check whether the given platform supports the parallel executor in UAT
		/// </summary>
		/// <param name="platform">Platform to check</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if the platform supports the parallel executor in UAT</returns>
		[Obsolete("Deprecated in UE5.8. All platforms support the parallel executor")]
		public static bool CanUseParallelExecutor(UnrealTargetPlatform platform, ILogger logger)
		{
			return true;
		}

		/// <summary>
		/// Gets the path for the XGE console executable
		/// </summary>
		/// <param name="outXgConsoleExe">On success, receives the path to the XGE console executable</param>
		/// <returns>True if the path was found, false otherwise</returns>
		public static bool TryGetXgConsoleExecutable(out string? outXgConsoleExe)
		{
			if (!OperatingSystem.IsWindows())
			{
				outXgConsoleExe = null;
				return false;
			}

			return XGE.TryGetXgConsoleExecutable(out outXgConsoleExe);
		}

		/// <summary>
		///
		/// </summary>
		public static void PreventAutoSDKSwitching()
		{
			UEBuildPlatformSDK.AllowAutoSDKSwitching = false;
		}

		/// <summary>
		/// 
		/// </summary>
		/// <param name="path"></param>
		public static void SetRemoteIniPath(string path)
		{
			UnrealBuildTool.SetRemoteIniPath(path);
		}

		/// <summary>
		/// Initialize UBT in the context of another host process (presumably UAT)
		/// </summary>
		/// <param name="commandLineArgs">Command Line arguments that UBT may need access to for initializing platforms</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if initialization was successful</returns>
		public static bool Initialize(string[] commandLineArgs, ILogger logger)
		{
			// Read the XML configuration files
			XmlConfig.ReadConfigFiles(null, null, logger);

			// Register all the platform classes
			UEBuildPlatform.RegisterPlatforms(false, false, commandLineArgs, logger);
			return true;
		}
	}
}
