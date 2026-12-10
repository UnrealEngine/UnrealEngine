// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Interface to allow exposing public methods from the toolchain to other assemblies
	/// </summary>
	public interface IAndroidToolChain
	{
		/// <summary>
		/// Returns the Android NDK Level
		/// </summary>
		/// <returns>The NDK Level</returns>
		int GetNdkApiLevelInt(int minNDK);

		/// <summary>
		/// Returns the Current NDK Version
		/// </summary>
		/// <returns>The NDK Version</returns>
		ulong GetNdkVersionInt();
	}

	/// <summary>
	/// Interface to allow exposing public methods from the Android deployment context to other assemblies
	/// </summary>
	public interface IAndroidDeploy
	{
		/// <summary>
		/// 
		/// </summary>
		bool FromMSBuild { get; }
		
		/// <summary>
		/// 
		/// </summary>
		bool NoObbs { get; }
		
		/// <summary>
		/// 
		/// </summary>
		/// <returns></returns>
		bool GetPackageDataInsideApk();

		/// <summary>
		/// 
		/// </summary>
		/// <param name="configuration"></param>
		/// <param name="isArchive"></param>
		/// <param name="isFromUAT"></param>
		bool GetDontBundleLibrariesInAPK(UnrealTargetConfiguration configuration, bool isArchive, bool isFromUAT);
		
		/// <summary>
		/// 
		/// </summary>
		/// <param name="architectures"></param>
		/// <param name="inPluginExtraData"></param>
		void SetAndroidPluginData(UnrealArchitectures architectures, List<string> inPluginExtraData);

		/// <summary>
		/// Plugins whose config is layered over the project config for packaging (AndroidConfigPlugin receipt properties)
		/// </summary>
		/// <param name="pluginDirectories">Plugin directories</param>
		void SetAndroidConfigPluginDirectories(IEnumerable<string> pluginDirectories);

		/// <summary>
		/// 
		/// </summary>
		/// <param name="projectFile"></param>
		/// <param name="projectName"></param>
		/// <param name="projectDirectory"></param>
		/// <param name="executablePath"></param>
		/// <param name="engineDirectory"></param>
		/// <param name="forDistribution"></param>
		/// <param name="cookFlavor"></param>
		/// <param name="configuration"></param>
		/// <param name="isDataDeploy"></param>
		/// <param name="disallowExternalFilesDir"></param>
		/// <param name="skipGradleBuild"></param>
		/// <param name="isArchive"></param>
		/// <returns></returns>
		bool PrepForUATPackageOrDeploy(FileReference projectFile, string projectName, DirectoryReference projectDirectory, string executablePath, string engineDirectory, bool forDistribution, string cookFlavor, UnrealTargetConfiguration configuration, bool isDataDeploy, bool disallowExternalFilesDir, bool skipGradleBuild, bool isArchive);

		/// <summary>
		/// 
		/// </summary>
		/// <param name="projectName"></param>
		/// <param name="projectDirectoryFullName"></param>
		/// <param name="type"></param>
		/// <param name="isEmbedded"></param>
		bool SavePackageInfo(string projectName, string projectDirectoryFullName, TargetType type, bool isEmbedded);
	}

	/// <summary>
	/// Public Android functions exposed to UAT
	/// </summary>
	public static class AndroidExports
	{
		private static AndroidToolChain? s_cachedToolChain;
		private static AndroidToolChain GetToolChain(FileReference? projectFile, ILogger logger)
		{
			if (s_cachedToolChain == null || !s_cachedToolChain.Equals(projectFile, logger))
			{
				s_cachedToolChain = new AndroidToolChain(projectFile, logger);
			}

			return s_cachedToolChain;
		}

		/// <summary>
		///
		/// </summary>
		/// <param name="projectFile"></param>
		/// <param name="inForcePackageData"></param>
		/// <returns></returns>
		public static IAndroidDeploy CreateDeploymentHandler(FileReference projectFile, bool inForcePackageData)
		{
			return new UEDeployAndroid(projectFile, inForcePackageData, Log.Logger);
		}

		/// <summary>
		/// Requests a clean Android packaging pass on the next package/deploy.
		/// Call after changing inputs that timestamp checks cannot detect.
		/// </summary>
		/// <param name="projectDirectory">Directory containing the project's .uproject file.</param>
		public static void InvalidatePackaging(DirectoryReference projectDirectory)
		{
			UEDeployAndroid.InvalidatePackaging(projectDirectory);
		}

		/// <summary>
		///
		/// </summary>
		/// <returns></returns>
		public static bool ShouldMakeSeparateApks()
		{
			return UEDeployAndroid.ShouldMakeSeparateApks();
		}

		/// <summary>
		///
		/// </summary>
		/// <param name="ndkArch"></param>
		/// <returns></returns>
		public static UnrealArch GetUnrealArch(string ndkArch)
		{
			return UEDeployAndroid.GetUnrealArch(ndkArch);
		}

		/// <summary>
		///
		/// </summary>
		/// <param name="sourceFile"></param>
		/// <param name="targetFile"></param>
		/// <param name="logger">Logger for output</param>
		/// <param name="stripAll">Whether to strip unneeded symbols or just debug symbols</param>
		public static void StripSymbols(FileReference sourceFile, FileReference targetFile, ILogger logger, bool stripAll = false)
		{
			PrepareForSymbolStripping(logger);
			AndroidToolChain.StripSymbols(sourceFile, targetFile, logger, stripAll);
		}

		/// <summary>
		/// Forces the toolchain's static init to run, which populates the strip binary paths. Call this once, on a single thread, before
		/// calling <see cref="StripSymbols"/> from several threads; afterwards StripSymbols only reads that state.
		/// </summary>
		/// <param name="logger">Logger for output</param>
		public static void PrepareForSymbolStripping(ILogger logger)
		{
			if (s_cachedToolChain == null)
			{
				GetToolChain(null, logger);
			}
		}

		/// <summary>
		/// Replaces a shared object file within an apk, copying the resulting apk to a requested destination
		/// </summary>
		/// <param name="sourceApk">Base apk</param>
		/// <param name="targetApk">Output location</param>
		/// <param name="soFile">The so file to replace</param>
		/// <param name="relativeSOFile">Path of the new SO file, relative to the apk</param>
		/// <param name="logger">Logger</param>
		public static void ReplaceSO(FileReference sourceApk, FileReference targetApk, FileReference soFile, string relativeSOFile, ILogger logger)
		{
			UEDeployAndroid.CopyAPKAndReplaceSO(sourceApk, targetApk, soFile, relativeSOFile, logger);
		}

		/// <summary>
		/// Signs the source APK for debug/development usage
		/// </summary>
		/// <param name="projectFile">UE Project file</param>
		/// <param name="sourceApkFile">APK to sign</param>
		/// <param name="targetApkFile">Location the signed APK is output to</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="zipAlign">Whether or not to align the zip before signing</param>
		public static void SignDebugApk(FileReference projectFile, FileReference sourceApkFile, FileReference targetApkFile, ILogger logger, bool zipAlign = false)
		{
			if (projectFile == null || !FileReference.Exists(projectFile))
			{
				throw new BuildException("Failed to sign apk. Project file reference is null or it does not exist");
			}
			if (sourceApkFile == null || !FileReference.Exists(sourceApkFile))
			{
				throw new BuildException("Failed to sign apk. Source file reference is null or it does not exist");
			}
			if (targetApkFile == null)
			{
				throw new BuildException("Failed to sign apk. Target file reference is null");
			}

			GetToolChain(projectFile, logger).SignApk(sourceApkFile, targetApkFile, zipAlign);
		}

		/// <summary>
		/// Obtains the version of Android build tools
		/// </summary>
		/// <param name="projectFile">UE project file</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Version of Android build tools</returns>
		public static string GetBuildToolsVersion(FileReference projectFile, ILogger logger)
		{
			return GetToolChain(projectFile, logger).GetBuildToolsVersion();
		}

		/// <summary>
		/// Obtains the path of Android build tools
		/// </summary>
		/// <param name="projectFile">UE project file</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Path to Android build tools</returns>
		public static string GetBuildToolsPath(FileReference projectFile, ILogger logger)
		{
			return GetToolChain(projectFile, logger).GetBuildToolsPath();
		}

		/// <summary>
		///
		/// </summary>
		/// <param name="target"></param>
		/// <param name="logger"></param>
		public static string GetAFSExecutable(UnrealTargetPlatform target, ILogger logger)
		{
			return UEDeployAndroid.GetAFSExecutable(target, logger);
		}
	}
}
