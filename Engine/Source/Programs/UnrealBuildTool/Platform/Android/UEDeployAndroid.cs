// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Globalization;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class UEDeployAndroid : UEBuildDeploy, IAndroidDeploy
	{
		private const string XML_HEADER = "<?xml version=\"1.0\" encoding=\"utf-8\"?>";

		// filename of current BundleTool
		private const string BUNDLETOOL_JAR = "bundletool-all-1.18.1.jar";

		// classpath of default android build tools gradle plugin
		private const string ANDROID_TOOLS_BUILD_GRADLE_VERSION = "com.android.tools.build:gradle:8.13.0";

		// default NDK version if not set
		private const string DEFAULT_NDK_VERSION = "27.2.12479018";

		// vulkan layers packaged into non-Shipping builds from Engine/Binaries/ThirdParty/Vulkan/Android/<abi>
		private static readonly string[] s_androidVulkanLayers = ["libVkLayer_khronos_validation.so", "libVkLayer_api_dump.so"];

		// list of supported aliased namespaces in manifest. First namespace in the list is the default one
		private static readonly List<AliasedXMLNamespace> s_manifestXMLNamespaces =
		[
			new AliasedXMLNamespace { Alias = "android", Url = "http://schemas.android.com/apk/res/android" },
			new AliasedXMLNamespace { Alias = "dist", Url = "http://schemas.android.com/apk/distribution" },
			new AliasedXMLNamespace { Alias = "tools", Url = "http://schemas.android.com/tools" },
		];

		// Minimum Android SDK that must be used for Java compiling
		readonly int _minimumSDKLevel = 36;

		// Minimum SDK version needed for App Bundles
		readonly int _minimumSDKLevelForBundle = 21;

		// Minimum SDK version needed for Gradle based on active plugins
		private int _minimumSDKLevelForGradle = 19;

		// Reserved Java keywords not allowed in package names without modification
		private static readonly string[] s_javaReservedKeywords = [
			"abstract", "assert", "boolean", "break", "byte", "case", "catch", "char", "class", "const", "continue", "default", "do",
			"double", "else", "enum", "extends", "final", "finally", "float", "for", "goto", "if", "implements", "import", "instanceof",
			"int", "interface", "long", "native", "new", "package", "private", "protected", "public", "return", "short", "static",
			"strictfp", "super", "switch", "synchronized", "this", "throw", "throws", "transient", "try", "void", "volatile", "while",
			"false", "null", "true"
		];

		protected FileReference? ProjectFile;

		/// <summary>
		/// Determines whether we package data inside the APK. Based on and  OR of "-ForcePackageData" being
		/// false and bPackageDataInsideApk in /Script/AndroidRuntimeSettings.AndroidRuntimeSettings being true
		/// </summary>
		protected bool PackageDataInsideApk = false;

		/// <summary>
		/// Ignore AppBundle (AAB) generation setting if "-ForceAPKGeneration" specified
		/// </summary>
		[CommandLine("-ForceAPKGeneration", Value = "true")]
		public bool ForceAPKGeneration = false;

		/// <summary>
		/// Do not use Gradle if previous APK exists and only libUnreal.so changed
		/// </summary>
		[CommandLine("-BypassGradlePackaging", Value = "true")]
		public bool BypassGradlePackaging = false;

		/// <summary>
		/// Whether UBT is invoked from MSBuild.
		/// If false will, disable bDontBundleLibrariesInAPK, unless forced .
		/// </summary>
		[CommandLine(Prefix = "-FromMsBuild", Value = "true")]
		public bool FromMSBuild = false;
		bool IAndroidDeploy.FromMSBuild => FromMSBuild;

		/// <summary>
		/// Forcing bDontBundleLibrariesInAPK to "true" or "false" ignoring any other option.
		/// </summary>
		[CommandLine("-ForceDontBundleLibrariesInAPK=")]
		public bool? ForceDontBundleLibrariesInAPK;

		/// <summary>
		/// Adds LD_PRELOAD'ed .so to capture all malloc/free/etc calls to libc.so and route them to our memory tracing.
		/// </summary>
		[CommandLine("-ScudoMemoryTracing", Value = "true")]
		public bool EnableScudoMemoryTracing = false;

		/// <summary>
		/// Makes build interation faster 
		/// </summary>
		[CommandLine("-FastIterate", Value = "true")]
		public bool FastIterate = false;
		
		/// <summary>
		/// Only generates gradle 
		/// </summary>
		[CommandLine("-OnlyGradleGeneration", Value = "true")]
		public bool OnlyGradleGeneration = false;

		/// <summary>
		/// Won't generate or use OBBs if set
		/// </summary>
		[CommandLine("-NoObbs", Value = "true")]
		public bool NoObbs = false;
		bool IAndroidDeploy.NoObbs => NoObbs;

		public UEDeployAndroid(FileReference? inProjectFile, bool inForcePackageData, ILogger inLogger)
			: base(inLogger)
		{
			ProjectFile = inProjectFile;

			// read the ini value and OR with the command line value
			bool iniValue = ReadPackageDataInsideApkFromIni(null);
			PackageDataInsideApk = inForcePackageData || iniValue == true;

			new CommandLineArguments(Environment.GetCommandLineArgs()).ApplyTo(this, Logger);
		}

		private UnrealPluginLanguage? _upl = null;
		private string _activeUPLFiles = "";
		private IoHash? _uplHashCode = null;
		private bool _arCorePluginEnabled = false;
		private bool _facebookPluginEnabled = false;
		private bool _eosSDKPluginEnabled = false;
		private UnrealArchitectures? _architectures = null;

		// Plugins whose config is layered over the project config, from AndroidConfigPlugin receipt properties (engine-relative).
		// Only GetConfigCacheIni and UPL read them. The constructor (PackageDataInsideApk), GetDontBundleLibrariesInAPK,
		// UAT's own reads and the toolchain read the project config only, so a config plugin must not set those keys.
		private List<DirectoryReference> _configPluginDirectories = [];

		public void SetAndroidConfigPluginDirectories(IEnumerable<string> pluginDirectories)
		{
			_configPluginDirectories = [.. pluginDirectories.Select(x => DirectoryReference.Combine(Unreal.EngineDirectory, x)).Distinct()];
			foreach (DirectoryReference pluginDirectory in _configPluginDirectories)
			{
				if (!DirectoryReference.Exists(pluginDirectory))
				{
					throw new BuildException("AndroidConfigPlugin directory {0} does not exist", pluginDirectory);
				}
				Logger.LogInformation("AndroidConfigPlugin: {PluginDirectory}", pluginDirectory);
			}
		}

		private static IEnumerable<string> CollectConfigPluginDirectories(TargetReceipt receipt)
		{
			return receipt.AdditionalProperties.Where(x => x.Name == "AndroidConfigPlugin").Select(x => x.Value);
		}

		public void SetAndroidPluginData(UnrealArchitectures architectures, List<string> inPluginExtraData)
		{
			_architectures = architectures;

			List<(string UEArch, string NativeArch)> archs = [.. architectures.Architectures.Select(x => (x.ToString(), GetNDKArch(x)))];

			// check if certain plugins are enabled
			_arCorePluginEnabled = false;
			_facebookPluginEnabled = false;
			_eosSDKPluginEnabled = false;
			_activeUPLFiles = "";
			foreach (string plugin in inPluginExtraData)
			{
				_activeUPLFiles += plugin + "\n";

				// check if the Facebook plugin was enabled
				if (plugin.Contains("OnlineSubsystemFacebook_UPL", StringComparison.Ordinal))
				{
					_facebookPluginEnabled = true;
					continue;
				}

				// check if the ARCore plugin was enabled
				if (plugin.Contains("GoogleARCoreBase_APL", StringComparison.Ordinal))
				{
					_arCorePluginEnabled = true;
					continue;
				}

				// check if the EOSShared plugin was enabled
				if (plugin.Contains("EOSSDK", StringComparison.Ordinal))
				{
					_eosSDKPluginEnabled = true;
					continue;
				}
			}

			_upl = new UnrealPluginLanguage(ProjectFile, inPluginExtraData, archs, s_manifestXMLNamespaces, UnrealTargetPlatform.Android, Logger);
			_uplHashCode = _upl.GetUPLHash();
			//			APL.SetTrace();
		}

		private void SetMinimumSDKLevelForGradle()
		{
			if (_facebookPluginEnabled)
			{
				_minimumSDKLevelForGradle = Math.Max(_minimumSDKLevelForGradle, 15);
			}
			if (_arCorePluginEnabled)
			{
				_minimumSDKLevelForGradle = Math.Max(_minimumSDKLevelForGradle, 19);
			}
			if (_eosSDKPluginEnabled)
			{
				_minimumSDKLevelForGradle = Math.Max(_minimumSDKLevelForGradle, 23);
			}
		}

		private ConfigHierarchy GetConfigCacheIni(ConfigHierarchyType type)
		{
			return ConfigCache.ReadHierarchy(type, DirectoryReference.FromFile(ProjectFile), UnrealTargetPlatform.Android, additionalPluginDirs: _configPluginDirectories);
		}

		private static bool ValidateSDK(string platformsDir, string apiString)
		{
			if (!Directory.Exists(platformsDir))
			{
				return false;
			}

			string sdkPlatformDir = Path.Combine(platformsDir, apiString);
			return Directory.Exists(sdkPlatformDir);
		}

		private int GetApiLevelInt(string apiString)
		{
			int dashIndex = apiString.LastIndexOf('-');
			if (dashIndex != -1 && Int32.TryParse(apiString.AsSpan(dashIndex + 1), out int version))
			{
				return version;
			}
			
			Logger.LogWarning("Unable to parse SDK API level '{ApiString}', it is expected to be of the form 'android-NN'", apiString);
			return 0;
		}

		private string? _cachedSDKLevel = null;
		private string GetSdkApiLevel(AndroidToolChain toolChain)
		{
			if (_cachedSDKLevel == null)
			{
				// ask the .ini system for what version to use
				ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
				string sdkLevel;
				ini.GetString("/Script/AndroidPlatformEditor.AndroidSDKSettings", "SDKAPILevel", out sdkLevel);

				// check for project override of SDK API level
				string projectSDKLevel;
				ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "SDKAPILevelOverride", out projectSDKLevel);
				projectSDKLevel = projectSDKLevel.Trim();
				if (!String.IsNullOrEmpty(projectSDKLevel))
				{
					sdkLevel = projectSDKLevel;
				}

				// if we want to use whatever version the ndk uses, then use that
				if (sdkLevel == "matchndk")
				{
					sdkLevel = toolChain.GetNdkApiLevel();
				}

				// run a command and capture output
				if (sdkLevel == "latest")
				{
					sdkLevel = AndroidToolChain.GetLargestApiLevel();
				}

				// make sure it is at least the minimum needed to compile
				int sdkLevelInt = GetApiLevelInt(sdkLevel);
				if (sdkLevelInt < _minimumSDKLevel)
				{
					Logger.LogInformation("Requires at least SDK API level {MinimumSDKLevel}, currently set to '{SDKLevel}'", _minimumSDKLevel, sdkLevel);
					sdkLevel = AndroidToolChain.GetLargestApiLevel();

					sdkLevelInt = GetApiLevelInt(sdkLevel);
					if (sdkLevelInt < _minimumSDKLevel)
					{
						sdkLevelInt = _minimumSDKLevel;
						sdkLevel = "android-" + _minimumSDKLevel.ToString();
						Logger.LogInformation("Gradle will attempt to download SDK API level {SDKLevelInt}", sdkLevelInt);
					}
				}

				// validate the platform SDK is installed
				string platformsDir = Path.Combine(Environment.ExpandEnvironmentVariables("%ANDROID_HOME%"), "platforms");
				if (!ValidateSDK(platformsDir, sdkLevel))
				{
					Logger.LogWarning("The SDK API requested '{SdkLevel}' not installed in {PlatformsDir}; Gradle will attempt to download it.", sdkLevel, platformsDir);
				}

				Logger.LogInformation("Building Java with SDK API level '{SDKLevel}'", sdkLevel);
				_cachedSDKLevel = sdkLevel;
			}

			return _cachedSDKLevel;
		}

		private string? _cachedBuildToolsVersion = null;
		private string? _lastAndroidHomePath = null;

		private string GetBuildToolsVersion(AndroidToolChain toolChain)
		{
			// return cached path if ANDROID_HOME has not changed
			string homePath = Environment.ExpandEnvironmentVariables("%ANDROID_HOME%");
			if (_cachedBuildToolsVersion != null && _lastAndroidHomePath == homePath)
			{
				return _cachedBuildToolsVersion;
			}

			_cachedBuildToolsVersion = toolChain.GetBuildToolsVersion();
			_lastAndroidHomePath = homePath;

			Logger.LogInformation("Building with Build Tools version '{CachedBuildToolsVersion}'", _cachedBuildToolsVersion);

			return _cachedBuildToolsVersion;
		}

		public static string GetOBBVersionNumber(int packageVersion)
		{
			string versionString = packageVersion.ToString("0");
			return versionString;
		}

		public bool GetPackageDataInsideApk()
		{
			return PackageDataInsideApk;
		}

		/// <summary>
		/// Reads the bPackageDataInsideApk from AndroidRuntimeSettings
		/// </summary>
		/// <param name="ini"></param>
		protected bool ReadPackageDataInsideApkFromIni(ConfigHierarchy? ini)
		{
			// make a new one if one wasn't passed in
			ini ??= GetConfigCacheIni(ConfigHierarchyType.Engine);

			// we check this a lot, so make it easy 
			bool iniPackageDataInsideApk;
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bPackageDataInsideApk", out iniPackageDataInsideApk);

			return iniPackageDataInsideApk;
		}

		public bool UseExternalFilesDir(bool disallowExternalFilesDir, ConfigHierarchy? ini = null)
		{
			if (disallowExternalFilesDir)
			{
				return false;
			}

			// make a new one if one wasn't passed in
			ini ??= GetConfigCacheIni(ConfigHierarchyType.Engine);

			// we check this a lot, so make it easy 
			bool useExternalFilesDir;
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bUseExternalFilesDir", out useExternalFilesDir);

			return useExternalFilesDir;
		}

		public bool IsPackagingForMetaQuest(string cookFlavor, ConfigHierarchy? ini = null)
		{
			// make a new one if one wasn't passed in
			ini ??= GetConfigCacheIni(ConfigHierarchyType.Engine);

			bool result = ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bPackageForMetaQuest", out bool packageForMetaQuest);

			return (result && packageForMetaQuest) || cookFlavor == "_OpenXR";
		}

		public bool DisableVerifyOBBOnStartUp(ConfigHierarchy? ini = null)
		{
			// make a new one if one wasn't passed in
			ini ??= GetConfigCacheIni(ConfigHierarchyType.Engine);

			// we check this a lot, so make it easy 
			bool disableVerifyOBBOnStartUp;
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bDisableVerifyOBBOnStartUp", out disableVerifyOBBOnStartUp);

			return disableVerifyOBBOnStartUp;
		}

		private static bool SafeDeleteFile(string filename, bool checkExists = true)
		{
			if (!checkExists || File.Exists(filename))
			{
				try
				{
					File.SetAttributes(filename, FileAttributes.Normal);
					File.Delete(filename);
					return true;
				}
				catch (System.UnauthorizedAccessException)
				{
					throw new BuildException("File '{0}' is in use; unable to modify it.", filename);
				}
				catch (System.Exception)
				{
					return false;
				}
			}
			return true;
		}

		public static void CopyFileDirectory(string sourceDir, string destDir, Dictionary<string, string>? replacements = null, string[]? excludes = null)
		{
			if (!Directory.Exists(sourceDir))
			{
				return;
			}

			string[] files = Directory.GetFiles(sourceDir, "*.*", SearchOption.AllDirectories);
			foreach (string filename in files)
			{
				if (excludes != null)
				{
					// skip files in excluded directories
					string directoryName = Path.GetFileName(Path.GetDirectoryName(filename))!;
					bool isExcluded = false;
					foreach (string exclude in excludes)
					{
						if (directoryName == exclude)
						{
							isExcluded = true;
							break;
						}
					}
					if (isExcluded)
					{
						continue;
					}
				}

				// skip template files
				if (Path.GetExtension(filename) == ".template")
				{
					continue;
				}

				// make the dst filename with the same structure as it was in SourceDir
				string destFilename = Path.Combine(destDir, Utils.MakePathRelativeTo(filename, sourceDir)).Replace('\\', Path.DirectorySeparatorChar).Replace('/', Path.DirectorySeparatorChar);

				// make the subdirectory if needed
				Directory.CreateDirectory(Path.GetDirectoryName(destFilename)!);

				// some files are handled specially
				string ext = Path.GetExtension(filename);
				if (ext == ".xml" && replacements != null)
				{
					string contents = File.ReadAllText(filename);

					// replace some variables
					foreach (KeyValuePair<string, string> pair in replacements)
					{
						contents = contents.Replace(pair.Key, pair.Value, StringComparison.Ordinal);
					}

					bool writeFile = true;
					if (File.Exists(destFilename))
					{
						string originalContents = File.ReadAllText(destFilename);
						if (contents == originalContents)
						{
							writeFile = false;
						}
					}

					// write out file if different
					if (writeFile)
					{
						SafeDeleteFile(destFilename);
						File.WriteAllText(destFilename, contents);
					}
				}
				else
				{
					SafeDeleteFile(destFilename);
					File.Copy(filename, destFilename);

					// preserve timestamp and clear read-only flags
					FileInfo destFileInfo = new(destFilename);
					destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
					File.SetLastWriteTimeUtc(destFilename, File.GetLastWriteTimeUtc(filename));
				}
			}
		}

		public static void DeleteDirectory(string inPath, ILogger logger, string subDirectoryToKeep = "")
		{
			// skip the dir we want to
			if (String.Equals(Path.GetFileName(inPath), subDirectoryToKeep, StringComparison.OrdinalIgnoreCase))
			{
				return;
			}

			// delete all files in here
			string[] files;
			try
			{
				files = Directory.GetFiles(inPath);
			}
			catch (Exception)
			{
				// directory doesn't exist so all is good
				return;
			}
			foreach (string filename in files)
			{
				try
				{
					// remove any read only flags
					FileInfo fileInfo = new(filename);
					fileInfo.Attributes &= ~FileAttributes.ReadOnly;
					fileInfo.Delete();
				}
				catch (Exception)
				{
					logger.LogInformation("Failed to delete all files in directory {InPath}. Continuing on...", inPath);
				}
			}

			string[] dirs = Directory.GetDirectories(inPath, "*.*", SearchOption.TopDirectoryOnly);
			foreach (string dir in dirs)
			{
				DeleteDirectory(dir, logger, subDirectoryToKeep);
				// try to delete the directory, but allow it to fail (due to SubDirectoryToKeep still existing)
				try
				{
					Directory.Delete(dir);
				}
				catch (Exception)
				{
					// do nothing
				}
			}
		}

		private static bool BinaryFileEquals(string sourceFilename, string destFilename)
		{
			if (!File.Exists(sourceFilename))
			{
				return false;
			}
			if (!File.Exists(destFilename))
			{
				return false;
			}

			FileInfo sourceInfo = new(sourceFilename);
			FileInfo destInfo = new(destFilename);
			if (sourceInfo.Length != destInfo.Length)
			{
				return false;
			}

			using (FileStream sourceStream = new(sourceFilename, FileMode.Open, FileAccess.Read, FileShare.Read))
			using (BinaryReader sourceReader = new(sourceStream))
			using (FileStream destStream = new(destFilename, FileMode.Open, FileAccess.Read, FileShare.Read))
			using (BinaryReader destReader = new(destStream))
			{
				while (true)
				{
					byte[] sourceData = sourceReader.ReadBytes(4096);
					byte[] destData = destReader.ReadBytes(4096);
					if (sourceData.Length != destData.Length)
					{
						return false;
					}
					if (sourceData.Length == 0)
					{
						return true;
					}
					if (!sourceData.SequenceEqual(destData))
					{
						return false;
					}
				}
			}
		}

		private bool CopyIfDifferent(string sourceFilename, string destFilename, bool log, bool contentCompare)
		{
			if (!File.Exists(sourceFilename))
			{
				return false;
			}

			bool destFileAlreadyExists = File.Exists(destFilename);
			bool needCopy = !destFileAlreadyExists;

			if (!needCopy)
			{
				if (contentCompare)
				{
					needCopy = !BinaryFileEquals(sourceFilename, destFilename);
				}
				else
				{
					FileInfo sourceInfo = new(sourceFilename);
					FileInfo destInfo = new(destFilename);

					if (sourceInfo.Length != destInfo.Length)
					{
						needCopy = true;
					}
					// Allow 1s slop in case one of the files is on a FAT volume, and the other is not
					else if (Math.Abs((File.GetLastWriteTimeUtc(sourceFilename) - File.GetLastWriteTimeUtc(destFilename)).TotalSeconds) > 1)
					{
						// destination file older than source
						needCopy = true;
					}
				}
			}

			if (needCopy)
			{
				if (log)
				{
					Logger.LogInformation("Copying {SourceFilename} to {DestFilename}", sourceFilename, destFilename);
				}

				if (destFileAlreadyExists)
				{
					SafeDeleteFile(destFilename, false);
				}
				File.Copy(sourceFilename, destFilename);
				File.SetLastWriteTimeUtc(destFilename, File.GetLastWriteTimeUtc(sourceFilename));

				// did copy
				return true;
			}

			// did not copy
			return false;
		}

		private void CleanCopyDirectory(string sourceDir, string destDir, string[]? excludes = null)
		{
			if (!Directory.Exists(sourceDir))
			{
				return;
			}
			if (!Directory.Exists(destDir))
			{
				CopyFileDirectory(sourceDir, destDir, null, excludes);
				return;
			}

			// copy files that are different and make a list of ones to keep
			string[] startingSourceFiles = Directory.GetFiles(sourceDir, "*.*", SearchOption.AllDirectories);
			List<string> filesToKeep = [];
			foreach (string filename in startingSourceFiles)
			{
				if (excludes != null)
				{
					// skip files in excluded directories
					string directoryName = Path.GetFileName(Path.GetDirectoryName(filename))!;
					bool isExcluded = false;
					foreach (string exclude in excludes)
					{
						if (directoryName == exclude)
						{
							isExcluded = true;
							break;
						}
					}
					if (isExcluded)
					{
						continue;
					}
				}

				// make the dest filename with the same structure as it was in SourceDir
				string destFilename = Path.Combine(destDir, Utils.MakePathRelativeTo(filename, sourceDir));

				// remember this file to keep
				filesToKeep.Add(destFilename);

				// only copy files that are new or different
				if (FilesAreDifferent(filename, destFilename))
				{
					if (File.Exists(destFilename))
					{
						// xml files may have been rewritten but contents still the same so check contents also
						string ext = Path.GetExtension(filename);
						if (ext == ".xml")
						{
							if (File.ReadAllText(filename) == File.ReadAllText(destFilename))
							{
								continue;
							}
						}

						// delete it so can copy over it
						SafeDeleteFile(destFilename);
					}
					else
					{
						// make the subdirectory if needed
						Directory.CreateDirectory(Path.GetDirectoryName(destFilename)!);
					}

					// copy it
					File.Copy(filename, destFilename);

					// preserve timestamp and clear read-only flags
					FileInfo destFileInfo = new(destFilename);
					destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
					File.SetLastWriteTimeUtc(destFilename, File.GetLastWriteTimeUtc(filename));

					Logger.LogInformation("Copied file {DestFilename}.", destFilename);
				}
			}

			// delete any files not in the keep list
			string[] startingDestFiles = Directory.GetFiles(destDir, "*.*", SearchOption.AllDirectories);
			foreach (string filename in startingDestFiles)
			{
				if (!filesToKeep.Contains(filename))
				{
					Logger.LogInformation("Deleting unneeded file {Filename}.", filename);
					SafeDeleteFile(filename);
				}
			}

			// delete any empty directories
			try
			{
				IEnumerable<string> baseDirectories = Directory.EnumerateDirectories(destDir, "*", SearchOption.AllDirectories).OrderByDescending(x => x);
				foreach (string directory in baseDirectories)
				{
					if (Directory.Exists(directory) && Directory.GetFiles(directory, "*.*", SearchOption.AllDirectories).Length == 0)
					{
						Logger.LogInformation("Cleaning Directory {Directory} as empty.", directory);
						Directory.Delete(directory, true);
					}
				}
			}
			catch (Exception)
			{
				// likely System.IO.DirectoryNotFoundException, ignore it
			}
		}

		public static string GetUnrealBuildFilePath(string engineDirectory)
		{
			return Path.GetFullPath(Path.Combine(engineDirectory, "Build/Android/Java"));
		}

		public static string GetUnrealPreBuiltFilePath(string engineDirectory)
		{
			return Path.GetFullPath(Path.Combine(engineDirectory, "Build/Android/Prebuilt"));
		}

		public static string GetUnrealJavaSrcPath()
		{
			return Path.Combine("src", "com", "epicgames", "unreal");
		}

		public static string GetUnrealJavaFilePath(string engineDirectory)
		{
			return Path.GetFullPath(Path.Combine(GetUnrealBuildFilePath(engineDirectory), GetUnrealJavaSrcPath()));
		}

		public static string GetUnrealJavaBuildSettingsFileName(string engineDirectory)
		{
			return Path.Combine(GetUnrealJavaFilePath(engineDirectory), "JavaBuildSettings.java");
		}

		public static string GetUnrealJavaDownloadShimFileName(string directory)
		{
			return Path.Combine(directory, "DownloadShim.java");
		}

		public static string GetUnrealTemplateJavaSourceDir(string directory)
		{
			return Path.Combine(GetUnrealBuildFilePath(directory), "JavaTemplates");
		}

		public static string GetUnrealTemplateJavaDestination(string directory, string fileName)
		{
			return Path.Combine(directory, fileName);
		}

		public static string GetUnrealJavaOBBDataFileName(string directory)
		{
			return Path.Combine(directory, "OBBData.java");
		}

		public class TemplateFile
		{
			public string SourceFile;
			public string DestinationFile;

			public TemplateFile(string sourceFile, string destinationFile)
			{
				SourceFile = sourceFile;
				DestinationFile = destinationFile;
			}
		}

		private static void MakeDirectoryIfRequired(string destFilename)
		{
			string destSubdir = Path.GetDirectoryName(destFilename)!;
			if (!Directory.Exists(destSubdir))
			{
				Directory.CreateDirectory(destSubdir);
			}
		}

		private int _cachedStoreVersion = -1;
		private int _cachedStoreVersionOffsetArm64 = 0;
		private int _cachedStoreVersionOffsetX8664 = 0;

		public int GetStoreVersion(UnrealArch? architecture)
		{
			if (_cachedStoreVersion < 1)
			{
				ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
				ini.GetInt32("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "StoreVersion", out int storeVersion);
				ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bUseChangeListAsStoreVersion", out bool useChangeListAsStoreVersion);

				// override store version with changelist if enabled
				if (useChangeListAsStoreVersion)
				{
					// make sure changelist is cached (clear unused warning)
					string engineVersion = ReadEngineVersion();

					if (engineVersion == null || !(Int32.TryParse(_engineChangelist, out int changelist)) || changelist == 0)
					{
						throw new BuildException("AndroidRuntimeSettings.bUseChangeListAsStoreVersion is enabled but no valid Engine version changelist was found!");
					}

					storeVersion = changelist;
				}

				bool isBuildMachine = Unreal.IsBuildMachine();
				Logger.LogInformation("GotStoreVersion found v{StoreVersion}. (bUseChangeListAsStoreVersion={UseChangeListAsStoreVersion} IsBuildMachine={IsBuildMachine} EngineChangeList={EngineChangeList})", storeVersion, useChangeListAsStoreVersion, isBuildMachine, _engineChangelist);

				_cachedStoreVersion = storeVersion;

				ini.GetInt32("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "StoreVersionOffsetArm64", out _cachedStoreVersionOffsetArm64);
				ini.GetInt32("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "StoreVersionOffsetX8664", out _cachedStoreVersionOffsetX8664);
			}

			if (architecture == UnrealArch.Arm64)
			{
				return _cachedStoreVersion + _cachedStoreVersionOffsetArm64;
			}
			else if (architecture == UnrealArch.X64)
			{
				return _cachedStoreVersion + _cachedStoreVersionOffsetX8664;
			}

			return _cachedStoreVersion;
		}

		private string? _cachedVersionDisplayName = null;

		public string GetVersionDisplayName(bool isEmbedded)
		{
			if (String.IsNullOrEmpty(_cachedVersionDisplayName))
			{
				ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
				ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "VersionDisplayName", out string versionDisplayName);

				if (Unreal.IsBuildMachine())
				{
					ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bAppendChangeListToVersionDisplayName", out bool appendChangeListToVersionDisplayName);
					if (appendChangeListToVersionDisplayName)
					{
						ReadEngineVersion();
						versionDisplayName = String.Format("{0}-{1}", versionDisplayName, _engineChangelist);
					}

					ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bAppendPlatformToVersionDisplayName", out bool appendPlatformToVersionDisplayName);
					if (appendPlatformToVersionDisplayName)
					{
						versionDisplayName = String.Format("{0}-Android", versionDisplayName);
					}

					// append optional text to version name if embedded build
					if (isEmbedded)
					{
						if (ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "EmbeddedAppendDisplayName", out string embeddedAppendDisplayName))
						{
							versionDisplayName += embeddedAppendDisplayName;
						}
					}
				}

				_cachedVersionDisplayName = versionDisplayName;
			}

			return _cachedVersionDisplayName;
		}

		public void WriteJavaOBBDataFile(string fileName, string packageName, List<string> obbSources, string cookFlavor, bool packageDataInsideApk, UnrealArch unrealArch)
		{
			Logger.LogInformation("\n==== Writing to OBB data file {FileName} ====", fileName);

			// always must write if file does not exist
			bool fileExists = File.Exists(fileName);
			bool mustWriteFile = !fileExists;

			string appType = "";
			if (cookFlavor.EndsWith("Client", StringComparison.Ordinal))
			{
				//				AppType = ".Client";		// should always be empty now; fix up the name in batch file instead
			}

			int storeVersion = GetStoreVersion(unrealArch);

			StringBuilder obbData = new("package " + packageName + ";\n\n");
			obbData.Append("public class OBBData\n{\n");
			obbData.Append("public static final String AppType = \"" + appType + "\";\n\n");
			obbData.Append("public static class XAPKFile {\npublic final boolean mIsMain;\npublic final String mFileVersion;\n");
			obbData.Append("public final long mFileSize;\nXAPKFile(boolean isMain, String fileVersion, long fileSize) {\nmIsMain = isMain;\nmFileVersion = fileVersion;\nmFileSize = fileSize;\n");
			obbData.Append("}\n}\n\n");

			// write the data here
			obbData.Append("public static final XAPKFile[] xAPKS = {\n");
			// For each obb file... but we only have one... for now anyway.
			bool first = obbSources.Count > 1;
			bool anyOBBExists = false;
			foreach (string obbSource in obbSources)
			{
				bool obbExists = File.Exists(obbSource);
				anyOBBExists |= obbExists;

				obbData.Append("new XAPKFile(\n" + (obbSource.Contains(".patch.", StringComparison.Ordinal) ? "false, // false signifies a patch file\n" : "true, // true signifies a main file\n"));
				obbData.AppendFormat("\"{0}\", // the version of the APK that the file was uploaded against\n", GetOBBVersionNumber(storeVersion));
				obbData.AppendFormat("{0}L // the length of the file in bytes\n", obbExists ? new FileInfo(obbSource).Length : 0);
				obbData.AppendFormat("){0}\n", first ? "," : "");
				first = false;
			}
			obbData.Append("};\n"); // close off data
			obbData.Append("};\n"); // close class definition off

			// see if we need to replace the file if it exists
			if (!mustWriteFile && fileExists)
			{
				string[] obbDataFile = File.ReadAllLines(fileName);

				// Must always write if AppType not defined
				bool hasAppType = false;
				foreach (string fileLine in obbDataFile)
				{
					if (fileLine.Contains("AppType =", StringComparison.Ordinal))
					{
						hasAppType = true;
						break;
					}
				}
				if (!hasAppType)
				{
					mustWriteFile = true;
				}

				// OBB must exist, contents must be different, and not packaging in APK to require replacing
				if (!mustWriteFile && anyOBBExists && !packageDataInsideApk && !obbDataFile.SequenceEqual((obbData.ToString()).Split('\n')))
				{
					mustWriteFile = true;
				}
			}

			if (mustWriteFile)
			{
				MakeDirectoryIfRequired(fileName);
				using (StreamWriter outputFile = new(fileName, false))
				{
					string[] obbSrc = obbData.ToString().Split('\n');
					foreach (string line in obbSrc)
					{
						outputFile.WriteLine(line);
					}
				}
			}
			else
			{
				Logger.LogInformation("\n==== OBB data file up to date so not writing. ====");
			}
		}

		public void WriteJavaDownloadSupportFiles(string shimFileName, IEnumerable<TemplateFile> templateFiles, Dictionary<string, string> replacements)
		{
			// Deal with the Shim first as that is a known target and is easy to deal with
			// If it exists then read it
			string[]? destFileContent = File.Exists(shimFileName) ? File.ReadAllLines(shimFileName) : null;

			StringBuilder shimFileContent = new("package com.epicgames.unreal;\n\n");

			shimFileContent.AppendFormat("import {0}.OBBDownloaderService;\n", replacements["$$PackageName$$"]);
			shimFileContent.AppendFormat("import {0}.DownloaderActivity;\n", replacements["$$PackageName$$"]);

			// Do OBB file checking without using DownloadActivity to avoid transit to another activity
			shimFileContent.Append("import android.app.Activity;\n");
			shimFileContent.Append("import com.google.android.vending.expansion.downloader.Helpers;\n");
			shimFileContent.AppendFormat("import {0}.OBBData;\n", replacements["$$PackageName$$"]);

			shimFileContent.Append("\n\npublic class DownloadShim\n{\n");
			shimFileContent.Append("\tpublic static OBBDownloaderService DownloaderService;\n");
			shimFileContent.Append("\tpublic static DownloaderActivity DownloadActivity;\n");
			shimFileContent.Append("\tpublic static Class<DownloaderActivity> GetDownloaderType() { return DownloaderActivity.class; }\n");

			// Do OBB file checking without using DownloadActivity to avoid transit to another activity
			shimFileContent.Append("\tpublic static boolean expansionFilesDelivered(Activity activity, int version) {\n");
			shimFileContent.Append("\t\tfor (OBBData.XAPKFile xf : OBBData.xAPKS) {\n");
			shimFileContent.Append("\t\t\tString fileName = Helpers.getExpansionAPKFileName(activity, xf.mIsMain, Integer.toString(version), OBBData.AppType);\n");
			shimFileContent.Append("\t\t\tGameActivity.Log.debug(\"Checking for file : \" + fileName);\n");
			shimFileContent.Append("\t\t\tString fileForNewFile = Helpers.generateSaveFileName(activity, fileName);\n");
			shimFileContent.Append("\t\t\tString fileForDevFile = Helpers.generateSaveFileNameDevelopment(activity, fileName);\n");
			shimFileContent.Append("\t\t\tGameActivity.Log.debug(\"which is really being resolved to : \" + fileForNewFile + \"\\n Or : \" + fileForDevFile);\n");
			shimFileContent.Append("\t\t\tif (Helpers.doesFileExist(activity, fileName, xf.mFileSize, false)) {\n");
			shimFileContent.Append("\t\t\t\tGameActivity.Log.debug(\"Found OBB here: \" + fileForNewFile);\n");
			shimFileContent.Append("\t\t\t}\n");
			shimFileContent.Append("\t\t\telse if (Helpers.doesFileExistDev(activity, fileName, xf.mFileSize, false)) {\n");
			shimFileContent.Append("\t\t\t\tGameActivity.Log.debug(\"Found OBB here: \" + fileForDevFile);\n");
			shimFileContent.Append("\t\t\t}\n");
			shimFileContent.Append("\t\t\telse return false;\n");
			shimFileContent.Append("\t\t}\n");
			shimFileContent.Append("\t\treturn true;\n");
			shimFileContent.Append("\t}\n");

			shimFileContent.Append("}\n");
			Logger.LogInformation("\n==== Writing to shim file {ShimFileName} ====", shimFileName);

			// If they aren't the same then dump out the settings
			if (destFileContent == null || !destFileContent.SequenceEqual((shimFileContent.ToString()).Split('\n')))
			{
				MakeDirectoryIfRequired(shimFileName);
				using (StreamWriter outputFile = new(shimFileName, false))
				{
					string[] shimSrc = shimFileContent.ToString().Split('\n');
					foreach (string line in shimSrc)
					{
						outputFile.WriteLine(line);
					}
				}
			}
			else
			{
				Logger.LogInformation("\n==== Shim data file up to date so not writing. ====");
			}

			// Now we move on to the template files
			foreach (TemplateFile template in templateFiles)
			{
				string[] templateSrc = File.ReadAllLines(template.SourceFile);
				string[]? templateDest = File.Exists(template.DestinationFile) ? File.ReadAllLines(template.DestinationFile) : null;

				for (int i = 0; i < templateSrc.Length; ++i)
				{
					string srcLine = templateSrc[i];
					bool changed = false;
					foreach (KeyValuePair<string, string> kvp in replacements)
					{
						if (srcLine.Contains(kvp.Key, StringComparison.Ordinal))
						{
							srcLine = srcLine.Replace(kvp.Key, kvp.Value, StringComparison.Ordinal);
							changed = true;
						}
					}
					if (changed)
					{
						templateSrc[i] = srcLine;
					}
				}

				Logger.LogInformation("\n==== Writing to template target file {File} ====", template.DestinationFile);

				if (templateDest == null || templateSrc.Length != templateDest.Length || !templateSrc.SequenceEqual(templateDest))
				{
					MakeDirectoryIfRequired(template.DestinationFile);
					using (StreamWriter outputFile = new(template.DestinationFile, false))
					{
						foreach (string line in templateSrc)
						{
							outputFile.WriteLine(line);
						}
					}
				}
				else
				{
					Logger.LogInformation("\n==== Template target file up to date so not writing. ====");
				}
			}
		}

		public void WriteCrashlyticsResources(string ueBuildPath, string packageName, bool isEmbedded, UnrealArch unrealArch)
		{
			System.DateTime currentDateTime = System.DateTime.Now;
			string buildID = Guid.NewGuid().ToString();

			string versionDisplayName = GetVersionDisplayName(isEmbedded);

			StringBuilder crashPropertiesContent = new("");
			crashPropertiesContent.Append("# This file is automatically generated by Crashlytics to uniquely\n");
			crashPropertiesContent.Append("# identify individual builds of your Android application.\n");
			crashPropertiesContent.Append("#\n");
			crashPropertiesContent.Append("# Do NOT modify, delete, or commit to source control!\n");
			crashPropertiesContent.Append("#\n");
			crashPropertiesContent.Append("# " + currentDateTime.ToString("D") + "\n");
			crashPropertiesContent.Append("version_name=" + versionDisplayName + "\n");
			crashPropertiesContent.Append("package_name=" + packageName + "\n");
			crashPropertiesContent.Append("build_id=" + buildID + "\n");
			crashPropertiesContent.Append("version_code=" + GetStoreVersion(unrealArch).ToString() + "\n");

			string crashPropertiesFileName = Path.Combine(ueBuildPath, "assets", "crashlytics-build.properties");
			MakeDirectoryIfRequired(crashPropertiesFileName);
			File.WriteAllText(crashPropertiesFileName, crashPropertiesContent.ToString());
			Logger.LogInformation("==== Write {CrashPropertiesFileName}  ====", crashPropertiesFileName);

			StringBuilder buildIDContent = new("");
			buildIDContent.Append("<?xml version=\"1.0\" encoding=\"utf-8\" standalone=\"no\"?>\n");
			buildIDContent.Append("<resources xmlns:tools=\"http://schemas.android.com/tools\">\n");
			buildIDContent.Append("<!--\n");
			buildIDContent.Append("  This file is automatically generated by Crashlytics to uniquely\n");
			buildIDContent.Append("  identify individual builds of your Android application.\n");
			buildIDContent.Append('\n');
			buildIDContent.Append("  Do NOT modify, delete, or commit to source control!\n");
			buildIDContent.Append("-->\n");
			buildIDContent.Append("<string tools:ignore=\"UnusedResources, TypographyDashes\" name=\"com.crashlytics.android.build_id\" translatable=\"false\">" + buildID + "</string>\n");
			buildIDContent.Append("</resources>\n");

			string buildIDFileName = Path.Combine(ueBuildPath, "res", "values", "com_crashlytics_build_id.xml");
			MakeDirectoryIfRequired(buildIDFileName);
			File.WriteAllText(buildIDFileName, buildIDContent.ToString());
			Logger.LogInformation("==== Write {BuildIDFileName}  ====", buildIDFileName);
		}

		public static string GetNDKArch(UnrealArch unrealArch)
		{
			if (unrealArch == UnrealArch.Arm64)
			{
				return "arm64-v8a";
			}
			else if (unrealArch == UnrealArch.X64)
			{
				return "x86_64";
			}

			throw new BuildException("Unknown Unreal architecture '{0}'", unrealArch);
		}

		public static UnrealArch GetUnrealArch(string ndkArch)
		{
			switch (ndkArch)
			{
				case "arm64-v8a":
				case "arm64": return UnrealArch.Arm64;
				case "x86_64":
				case "x64": return UnrealArch.X64;

				//				default: throw new BuildException("Unknown NDK architecture '{0}'", NDKArch);
				// future-proof by returning arm64 for unknown
				default: return UnrealArch.Arm64;
			}
		}

		private static void StripDebugSymbols(string sourceFileName, string targetFileName, UnrealArch unrealArch, ILogger logger, bool stripAll = false)
		{
			AndroidToolChain.StripSymbols(new FileReference(sourceFileName), new FileReference(targetFileName), unrealArch, logger, stripAll);
		}

		private static List<string> GetSODependencies(string soFilename)
		{
			List<string> dependencyList = [];
			string readElfExecutable = AndroidToolChain.GetReadElfExecutablePath();
			string? output = Utils.RunLocalProcessAndReturnStdOut(readElfExecutable, "--dynamic \"" + soFilename + "\"");
			if (output != null)
			{
				// ex:   0x0000000000000001 (NEEDED)         Shared library: [libGLESv3.so]
				int scanStart = 0;
				int sharedIndex = output.IndexOf("Shared library: [", scanStart, StringComparison.Ordinal);
				while (sharedIndex >= 0)
				{
					scanStart = sharedIndex + 17;
					int endIndex = output.IndexOf(']', scanStart);
					if (endIndex > 0)
					{
						string sharedLib = output.Substring(scanStart, endIndex - scanStart);

						// strip off lib (not needed for System.loadLibrary()
						if (sharedLib.StartsWith("lib", StringComparison.Ordinal))
						{
							sharedLib = sharedLib.Substring(3);
						}
						// strip off .so (not needed for System.loadLibrary()
						if (sharedLib.EndsWith(".so", StringComparison.Ordinal))
						{
							sharedLib = sharedLib.Substring(0, sharedLib.Length - 3);
						}

						dependencyList.Add(sharedLib);
					}
					else
					{
						// Unpaired [, break due to unexpected result
						break;
					}
					scanStart = endIndex + 1;
					sharedIndex = output.IndexOf("Shared library: [", scanStart, StringComparison.Ordinal);
				}
			}
			return dependencyList;
		}

		private static bool IsSO16KbCompatible(string fileName)
		{
			string readElfExecutable = AndroidToolChain.GetReadElfExecutablePath();
			string stdOutput = Utils.RunLocalProcessAndReturnStdOut(readElfExecutable, $"--elf-output-style=JSON --program-headers \"{fileName}\"");

			ReadElfOutput output = default;
			bool parsedOk = false;
			try
			{
				// expected in NDK >= 27
				List<ReadElfOutput>? jsonOutput = JsonSerializer.Deserialize<List<ReadElfOutput>>(stdOutput);
				if (jsonOutput != null)
				{
					output = jsonOutput.First();
					parsedOk = true;
				}
			}
			catch (Exception)
			{
				// ignored
			}

			if (!parsedOk)
			{
				try
				{
					// expected in NDK 25
					List<Dictionary<string, ReadElfOutput>>? jsonOutput = JsonSerializer.Deserialize<List<Dictionary<string, ReadElfOutput>>>(stdOutput);
					if (jsonOutput != null)
					{
						output = jsonOutput.First().First().Value;
						parsedOk = true;
					}
				}
				catch (Exception)
				{
					// ignored
				}
			}

			if (!parsedOk || output.ProgramHeaders == null || output.ProgramHeaders.Count == 0)
			{
				// don't fail the build if we can't check alignment
				return true;
			}

			bool isAlignmentOk = true;

			foreach (ReadElfProgramHeaderWrapper wrapper in output.ProgramHeaders)
			{
				ReadElfProgramHeader programHeader = wrapper.ProgramHeader;

				if (programHeader.Type.Name == "PT_LOAD")
				{
					isAlignmentOk &= programHeader.Alignment >= 16 * 1024;
				}
			}

			return isAlignmentOk;
		}

		private struct ReadElfOutput
		{
			public required List<ReadElfProgramHeaderWrapper> ProgramHeaders { get; set; }
		}

		private struct ReadElfProgramHeaderWrapper
		{
			public ReadElfProgramHeader ProgramHeader { get; set; }
		}

		private struct ReadElfProgramHeader
		{
			public ReadElfProgramHeaderType Type { get; set; }
			public int Alignment { get; set; }
		}

		private struct ReadElfProgramHeaderType
		{
			// only present in NDK >=27
			[JsonPropertyName("Name")]
			public string MaybeName { get; set; }

			// in NDK 25 this is a string, in NDK >=27 it's an int
			[JsonPropertyName("Value")]
			public object MaybeValue { get; set; }

			private string MaybeValueAsString => MaybeValue?.ToString() ?? String.Empty;

			[JsonIgnore]
			public string Name => !String.IsNullOrEmpty(MaybeName) ? MaybeName : MaybeValueAsString;
		}

		private void CheckSOInFolderAre16KbCompatible(string folderPath)
		{
			try
			{
				IEnumerable<string> soFiles = Directory.EnumerateFiles(folderPath, "*.so", SearchOption.AllDirectories);

				foreach (string soFile in soFiles)
				{
					if (!IsSO16KbCompatible(soFile))
					{
						Logger.LogWarning("Library '{SOFile}' is NOT compatible with 16kb page size alignment.", soFile);
					}
				}
			}
			catch (Exception)
			{
				// ignored
			}
		}

		private void CheckSOInGradleFolderAre16KbCompatible(string gradlePath)
		{
			foreach (string ndkArch in new[] { "arm64-v8a", "x86_64" })
			{
				CheckSOInFolderAre16KbCompatible($"{gradlePath}/jniLibs/{ndkArch}");
				CheckSOInFolderAre16KbCompatible($"{gradlePath}/libs/{ndkArch}");
			}
		}

		private static void CopySO(string finalName, string sourceName)
		{
			// check to see if file is newer than last time we copied
			bool fileExists = File.Exists(finalName);
			TimeSpan diff = File.GetLastWriteTimeUtc(finalName) - File.GetLastWriteTimeUtc(sourceName);
			if (!fileExists || diff.TotalSeconds < -1 || diff.TotalSeconds > 1)
			{
				SafeDeleteFile(finalName);

				string? directoryName = Path.GetDirectoryName(finalName);
				if (directoryName != null)
				{
					Directory.CreateDirectory(directoryName);
					File.Copy(sourceName, finalName, true);

					// make sure it's writable if the source was readonly (e.g. autosdks)
					new FileInfo(finalName).IsReadOnly = false;
					File.SetLastWriteTimeUtc(finalName, File.GetLastWriteTimeUtc(sourceName));
				}
			}
		}

		public static string GetPlatformNDKHostName()
		{
			if (OperatingSystem.IsLinux())
			{
				return "linux-x86_64";
			}
			else if (OperatingSystem.IsMacOS())
			{
				return "darwin-x86_64";
			}

			return "windows-x86_64";
		}

		private static void CopySTL(string unrealBuildPath, string ndkArch)
		{
			// copy it in!
			string sourceSTLSOName = Environment.ExpandEnvironmentVariables("%NDKROOT%/sources/cxx-stl/llvm-libc++/libs/") + ndkArch + "/libc++_shared.so";
			if (!File.Exists(sourceSTLSOName))
			{
				// NDK25 has changed a directory where it stores libs, check it instead
				string ndkTargetTripletName = (ndkArch == "x86_64") ? "x86_64-linux-android" : "aarch64-linux-android";
				sourceSTLSOName = Environment.ExpandEnvironmentVariables("%NDKROOT%/toolchains/llvm/prebuilt/") + GetPlatformNDKHostName() + "/sysroot/usr/lib/" + ndkTargetTripletName + "/libc++_shared.so";
			}
			string finalSTLSOName = unrealBuildPath + "/jni/" + ndkArch + "/libc++_shared.so";

			CopySO(finalSTLSOName, sourceSTLSOName);
		}

		private static void CopyPSOService(string unrealBuildPath, string preBuiltPath, string ndkArch)
		{
			// copy it in!
			string sourceSOName = Path.Combine(preBuiltPath, "PSOService/Android/Release/" + ndkArch) + "/libpsoservice.so";
			string finalSOName = unrealBuildPath + "/jni/" + ndkArch + "/libpsoservice.so";

			CopySO(finalSOName, sourceSOName);
		}

		private static void CopySwappy(string unrealBuildPath, string ndkArch, UnrealTargetConfiguration configuration)
		{
			string buildConfig = configuration == UnrealTargetConfiguration.Debug ? "debug" : "release";
			string sourceSOName = Path.Combine(Unreal.EngineDirectory.ToString(), "Source", "ThirdParty", "GoogleGameSDK", "gamesdk", "libs", buildConfig, ndkArch) + "/libswappy.so";
			string finalSOName = unrealBuildPath + "/jni/" + ndkArch + "/libswappy.so";

			CopySO(finalSOName, sourceSOName);
		}

		void LogBuildSetup()
		{
			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bBuildForES31", out bool buildForES31);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bSupportsVulkan", out bool supportsVulkan);

			Logger.LogInformation("bBuildForES31: {BuildForES31}", (buildForES31 ? "true" : "false"));
			Logger.LogInformation("bSupportsVulkan: {SupportsVulkan}", (supportsVulkan ? "true" : "false"));
		}

		void CopyVulkanLayers(string unrealBuildPath, string ndkArch, string configuration)
		{
			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bSupportsVulkan", out bool supportsVulkan);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bSupportsVulkanSM5", out bool supportsVulkanSM5);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bSupportsVulkanSM6", out bool supportsVulkanSM6);

			bool copyVulkanLayers = (supportsVulkan || supportsVulkanSM5 || supportsVulkanSM6) && (configuration != "Shipping");
			if (copyVulkanLayers)
			{
				string vulkanLayersDir = Path.Combine(Unreal.EngineDirectory.ToString(), "Binaries", "ThirdParty", "Vulkan", "Android", ndkArch);
				if (Directory.Exists(vulkanLayersDir))
				{
					string destDir = Path.Combine(unrealBuildPath, "libs", ndkArch);
					Directory.CreateDirectory(destDir);
					foreach (string layerFilename in s_androidVulkanLayers)
					{
						string sourceFilename = Path.Combine(vulkanLayersDir, layerFilename);
						if (!File.Exists(sourceFilename))
						{
							Logger.LogWarning("{LayerFilename} vulkan layer not found at {VulkanLayersDir}, skipping", layerFilename, vulkanLayersDir);
							continue;
						}

						Logger.LogInformation("Copying {LayerFilename} vulkan layer from {VulkanLayersDir}", layerFilename, vulkanLayersDir);
						string destFilename = Path.Combine(destDir, layerFilename);
						SafeDeleteFile(destFilename);
						File.Copy(sourceFilename, destFilename);
						FileInfo destFileInfo = new(destFilename);
						destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
						File.SetLastWriteTimeUtc(destFilename, File.GetLastWriteTimeUtc(sourceFilename));
					}
				}
				else
				{
					Logger.LogWarning("Vulkan layers directory not found at {VulkanLayersDir}, skipping", vulkanLayersDir);
				}

				AndroidPlatformSDK.GetPath(ini, "/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "DebugVulkanLayerDirectory", out string debugVulkanLayerDirectory);
				Logger.LogInformation("DebugVulkanLayerDirectory {LayerDir}", debugVulkanLayerDirectory);

				if (!String.IsNullOrEmpty(debugVulkanLayerDirectory))
				{
					debugVulkanLayerDirectory = Environment.ExpandEnvironmentVariables(debugVulkanLayerDirectory);
					if (!Path.IsPathRooted(debugVulkanLayerDirectory))
					{
						debugVulkanLayerDirectory = Path.Combine(Unreal.RootDirectory.ToString(), debugVulkanLayerDirectory);
					}

					string layersDir = Path.Combine(debugVulkanLayerDirectory, ndkArch);

					if (Directory.Exists(layersDir))
					{
						string destDir = Path.Combine(unrealBuildPath, "libs", ndkArch);
						Logger.LogInformation("Copying Debug vulkan layers from {DebugVulkanLayerDirectory} to {DestDir}", debugVulkanLayerDirectory, destDir);

						if (!Directory.Exists(destDir))
						{
							Directory.CreateDirectory(destDir);
						}
						CopyFileDirectory(layersDir, destDir);
					}
					else
					{
						Logger.LogWarning("DebugVulkanLayerDirectory vulkan layers not found at {DebugVulkanLayerDirectory}, skipping", debugVulkanLayerDirectory);
					}
				}
			}
		}

		void CopyClangSanitizerLib(AndroidToolChain toolChain, string unrealBuildPath, string ndkArch, AndroidToolChain.ClangSanitizer sanitizer)
		{
			string architecture = "-aarch64";
			switch (ndkArch)
			{
				case "armeabi-v7a":
					architecture = "-arm";
					break;
				case "x86_64":
					architecture = "-x86_64";
					break;
				case "x86":
					architecture = "-i686";
					break;
			}

			string libName = "asan";
			switch (sanitizer)
			{
				case AndroidToolChain.ClangSanitizer.HwAddress:
					{
						// no need to bundle asan .so in NDK r26b+
						libName = AndroidToolChain.HasEmbeddedHWASanSupport() ? String.Empty : "hwasan";
						break;
					}
				case AndroidToolChain.ClangSanitizer.UndefinedBehavior:
					libName = "ubsan_standalone";
					break;
				case AndroidToolChain.ClangSanitizer.UndefinedBehaviorMinimal:
					libName = "ubsan_minimal";
					break;
				case AndroidToolChain.ClangSanitizer.Thread:
					libName = "tsan";
					break;
			}

			string sanitizerFullLibName = String.IsNullOrEmpty(libName) ? String.Empty : "libclang_rt." + libName + architecture + "-android.so";

			// NDK r26b+ needs different wrap.sh script
			string wrapShName = sanitizer == AndroidToolChain.ClangSanitizer.HwAddress && AndroidToolChain.HasEmbeddedHWASanSupport() ? "hwasan.sh" : "asan.sh";

			string wrapShFilePath = Path.Combine(Environment.ExpandEnvironmentVariables("%NDKROOT%"), "wrap.sh", wrapShName);

			string platformHostName = GetPlatformNDKHostName();

			string libsVersion = AndroidToolChain.GetClangVersionString();
			if (toolChain.GetNdkVersionInt() >= 270000)
			{
				libsVersion = AndroidToolChain.GetClangVersionMajor().ToString(CultureInfo.InvariantCulture);
			}

			string sanitizerLib = String.IsNullOrEmpty(sanitizerFullLibName) ?
				String.Empty :
				Path.Combine(Environment.ExpandEnvironmentVariables("%NDKROOT%"), "toolchains", "llvm", "prebuilt", platformHostName, (AndroidToolChain.HasEmbeddedHWASanSupport() ? "lib" : "lib64"), "clang", libsVersion, "lib", "linux", sanitizerFullLibName);

			if (!String.IsNullOrEmpty(sanitizerLib))
			{
				if (File.Exists(sanitizerLib))
				{
					string libDestDir = Path.Combine(unrealBuildPath, "libs", ndkArch);
					Directory.CreateDirectory(libDestDir);

					string libDestFilePath = Path.Combine(libDestDir, sanitizerFullLibName);
					Logger.LogInformation("Copying {LibName} lib from {SanitizerLib} to {LibDestFilePath}", libName, sanitizerLib, libDestFilePath);
					File.Copy(sanitizerLib, libDestFilePath, true);
				}
				else
				{
					throw new BuildException("No {0} lib found in {1}", libName, sanitizerLib);
				}
			}

			if (File.Exists(wrapShFilePath))
			{
				string wrapDestDir = Path.Combine(unrealBuildPath, "resources", "lib", ndkArch);
				Directory.CreateDirectory(wrapDestDir);

				string wrapDestFilePath = Path.Combine(wrapDestDir, "wrap.sh");
				Logger.LogInformation("Copying wrap.sh from {WrapShFilePath} to {WrapDestFilePath}", wrapShFilePath, wrapDestFilePath);

				string wrapShContent = File.ReadAllText(wrapShFilePath);
				// replace the hwasan.sh with a debuggable script.
				// see https://developer.android.com/ndk/guides/wrap-script#debugging_when_using_wrapsh
				// first, check that this is the hwasan.sh we're expecting:
				if (wrapShFilePath.Contains("hwasan.sh", StringComparison.Ordinal))
				{
					if (wrapShContent.Replace("\n", "", StringComparison.Ordinal).Replace("\r", "", StringComparison.Ordinal) == @"#!/system/bin/shLD_HWASAN=1 exec ""$@""")
					{
						Logger.LogInformation("Substituting {WrapShFilePath} with debuggable version.", wrapShFilePath);
						wrapShContent =
@"#!/system/bin/sh
HERE=$(cd ""$(dirname ""$0"")"" && pwd)

cmd=$1
shift

# This must be called *before* `LD_PRELOAD` is set. Otherwise, if this is a 32-
# bit app running on a 64-bit device, the 64-bit getprop will fail to load
# because it will preload a 32-bit ASan runtime.
# https://github.com/android/ndk/issues/1744
os_version=$(getprop ro.build.version.sdk)

if [ ""$os_version"" -eq ""27"" ]; then
	cmd=""$cmd -Xrunjdwp:transport=dt_android_adb,suspend=n,server=y -Xcompiler-option --debuggable $@""
elif [ ""$os_version"" -eq ""28"" ]; then
	cmd=""$cmd -XjdwpProvider:adbconnection -XjdwpOptions:suspend=n,server=y -Xcompiler-option --debuggable $@""
else
	cmd=""$cmd -XjdwpProvider:adbconnection -XjdwpOptions:suspend=n,server=y $@""
fi

LD_HWASAN=1 exec $cmd";
					}
					else
					{
						Logger.LogWarning("Warning: The generated APK may not be debuggable. Unrecognized {WrapShFilePath} was not replaced with a debuggable script.", wrapShFilePath);
					}
				}
				// handle any CRLF that may have crept in from windows text file handling.
				wrapShContent = wrapShContent.Replace("\r", "", StringComparison.Ordinal);
				File.WriteAllText(wrapDestFilePath, wrapShContent);

				FileAttributes attributes = File.GetAttributes(wrapDestFilePath);
				attributes &= ~FileAttributes.ReadOnly;
				File.SetAttributes(wrapDestFilePath, attributes);
			}
			else
			{
				throw new BuildException("No asan wrap.sh found in {0}", wrapShFilePath);
			}
		}

		void CopyScudoMemoryTracerLib(string unrealBuildPath, UnrealArch unrealArch, string ndkArch, string packageName)
		{
			if (unrealArch != UnrealArch.Arm64 && unrealArch != UnrealArch.X64)
			{
				throw new BuildException("ScudoMemoryTrace not supported for arch {0}", unrealArch.ToString());
			}

			string scudoMemoryTraceLib = Path.Combine(Unreal.EngineDirectory.ToString(), "Build", "Android", "Prebuilt", "ScudoMemoryTrace", ndkArch, "libScudoMemoryTrace.so");

			string wrapSh = Path.Combine(Unreal.EngineDirectory.ToString(), "Build", "Android", "Prebuilt", "ScudoMemoryTrace", "wrap.sh");

			if (File.Exists(scudoMemoryTraceLib) && File.Exists(wrapSh))
			{
				string libDestDir = Path.Combine(unrealBuildPath, "libs", ndkArch);
				string libDest = Path.Combine(libDestDir, "libScudoMemoryTrace.so");
				Directory.CreateDirectory(libDestDir);
				if (!CopyIfDifferent(scudoMemoryTraceLib, libDest, true, false))
				{
					Logger.LogInformation("{LibDest} is up to date", libDest);
				}

				string wrapDestDir = Path.Combine(unrealBuildPath, "resources", "lib", ndkArch);
				Directory.CreateDirectory(wrapDestDir);
				string wrapDestFilePath = Path.Combine(wrapDestDir, "wrap.sh");

				Dictionary<string, string> replacements = new()
				{
					{ "${PACKAGE_NAME}", packageName },
				};
				string wrapShText = File.ReadAllText(wrapSh);
				foreach (KeyValuePair<string, string> kvp in replacements)
				{
					wrapShText = wrapShText.Replace(kvp.Key, kvp.Value, StringComparison.Ordinal);
				}

				if (!File.Exists(wrapDestFilePath) || File.ReadAllText(wrapDestFilePath) != wrapShText)
				{
					Logger.LogInformation("Writing {WrapDestFilePath}", wrapDestFilePath);
					File.WriteAllText(wrapDestFilePath, wrapShText);
				}
				else
				{
					Logger.LogInformation("{WrapDestFilePath} is up to date", wrapDestFilePath);
				}
			}
			else
			{
				throw new BuildException("No ScudoMemoryTrace found in {0} or wrap.sh in {1}", scudoMemoryTraceLib, wrapSh);
			}
		}

		private static int RunCommandLineProgramAndReturnResultOutput(string workingDirectory, string command, string arguments, ILogger logger, out string output, string? overrideDesc = null, bool useShellExecute = false)
		{
			// Process Arguments follow windows conventions in .NET Core
			// Which means single quotes ' are not considered quotes.
			// see https://github.com/dotnet/runtime/issues/29857
			// also see UE-102580
			// for rules see https://docs.microsoft.com/en-us/cpp/cpp/main-function-command-line-args
			if (arguments.Contains('\'', StringComparison.Ordinal))
			{
				arguments = arguments.Replace("\"", "\\\"", StringComparison.Ordinal);
				arguments = arguments.Replace('\'', '\"');
			}

			if (overrideDesc == null)
			{
				logger.LogInformation("\nRunning: {Command} {Params}", command, arguments);
			}
			else if (!String.IsNullOrEmpty(overrideDesc))
			{
				logger.LogInformation("{Message}", overrideDesc);
				logger.LogDebug("\nRunning: {Command} {Params}", command, arguments);
			}

			ProcessStartInfo startInfo = new();
			startInfo.WorkingDirectory = workingDirectory;
			startInfo.FileName = command;
			startInfo.Arguments = arguments;
			startInfo.UseShellExecute = useShellExecute;
			startInfo.WindowStyle = ProcessWindowStyle.Minimized;
			startInfo.RedirectStandardOutput = true;
			startInfo.RedirectStandardError = true;

			string procOutput = String.Empty;

			Process proc = new();
			proc.StartInfo = startInfo;
			proc.OutputDataReceived += (s, e) => procOutput += (e.Data != null) ? e.Data + Environment.NewLine : "";
			proc.ErrorDataReceived += (s, e) => procOutput += (e.Data != null) ? e.Data + Environment.NewLine : "";

			proc.Start();
			proc.BeginOutputReadLine();
			proc.BeginErrorReadLine();
			proc.WaitForExit();

			output = procOutput;
			return proc.ExitCode;
		}

		private enum FilterAction
		{
			Skip,
			Replace,
			Error
		}

		private class FilterOperation
		{
			public FilterAction Action;
			public string Condition;
			public string Match;
			public string ReplaceWith;

			public FilterOperation(FilterAction inAction, string inCondition, string inMatch, string inReplaceWith)
			{
				Action = inAction;
				Condition = inCondition;
				Match = inMatch;
				ReplaceWith = inReplaceWith;
			}
		}

		private static List<FilterOperation>? s_activeStdOutFilter = null;

		static List<string> ParseCSVString(string input)
		{
			List<string> results = [];
			StringBuilder workString = new();

			int finalIndex = input.Length;
			int currentIndex = 0;
			bool inQuote = false;

			while (currentIndex < finalIndex)
			{
				char curChar = input[currentIndex++];

				if (inQuote)
				{
					if (curChar == '\\')
					{
						if (currentIndex < finalIndex)
						{
							curChar = input[currentIndex++];
							workString.Append(curChar);
						}
					}
					else if (curChar == '"')
					{
						inQuote = false;
					}
					else
					{
						workString.Append(curChar);
					}
				}
				else
				{
					if (curChar == '"')
					{
						inQuote = true;
					}
					else if (curChar == ',')
					{
						results.Add(workString.ToString());
						workString.Clear();
					}
					else if (!Char.IsWhiteSpace(curChar))
					{
						workString.Append(curChar);
					}
				}
			}
			if (currentIndex > 0)
			{
				results.Add(workString.ToString());
			}

			return results;
		}

		static void ParseFilterFile(string filename)
		{

			if (File.Exists(filename))
			{
				s_activeStdOutFilter = [];

				string[] filterContents = File.ReadAllLines(filename);
				foreach (string fileLine in filterContents)
				{
					List<string> parts = ParseCSVString(fileLine);

					if (parts.Count > 1)
					{
						if (parts[0].Equals("S", StringComparison.Ordinal))
						{
							s_activeStdOutFilter.Add(new FilterOperation(FilterAction.Skip, parts[1], "", ""));
						}
						else if (parts[0].Equals("R", StringComparison.Ordinal))
						{
							if (parts.Count == 4)
							{
								s_activeStdOutFilter.Add(new FilterOperation(FilterAction.Replace, parts[1], parts[2], parts[3]));
							}
						}
						else if (parts[0].Equals("E", StringComparison.Ordinal))
						{
							if (parts.Count == 4)
							{
								s_activeStdOutFilter.Add(new FilterOperation(FilterAction.Error, parts[1], parts[2], parts[3]));
							}
						}
					}
				}

				if (s_activeStdOutFilter.Count == 0)
				{
					s_activeStdOutFilter = null;
				}
			}
		}

		/// <summary>
		/// Captures Gradle failure context (compiler errors, failing task name, "What went wrong" block,
		/// suggestions) as stdout/stderr lines stream through <see cref="FilterStdOutErr"/>, then formats
		/// a human-readable report that gets embedded in the BuildException thrown on non-zero exit. The
		/// goal is for Horde and any other downstream issue reporter to surface the real cause of the
		/// failure (file:line, failing task, etc.) instead of just "cmd.exe failed with args ...".
		/// </summary>
		private class GradleFailureCapture
		{
			private enum Mode
			{
				Normal,
				InCompilerError,
				InFailureBlock,
				InWhatWentWrong,
				InTry,
				InExceptionTrace
			}

			// javac / AIDL / Kotlin (javac-style) compile error: "<path>.<ext>:<line>: error: <message>"
			private static readonly Regex s_javacErrorPattern = new(
				@"^(.+\.(?:java|kt|aidl|kts)):\d+:\s*error:",
				RegexOptions.Compiled);

			// Kotlin compiler format: "e: file:///path/File.kt:<line>:<col> <message>"
			private static readonly Regex s_kotlinErrorPattern = new(
				@"^e:\s*file://.+\.kt:\d+:\d+\s",
				RegexOptions.Compiled);

			// Gradle task failure line: "> Task :app:compileDebugJavaWithJavac FAILED"
			private static readonly Regex s_taskFailedPattern = new(
				@"^>\s+Task\s+(\S+)\s+FAILED\s*$",
				RegexOptions.Compiled);

			// Network errors worth retrying. Other 4xx codes are excluded: a bad distributionUrl or 404 will not fix itself.
			private static readonly Regex s_transientNetworkErrorPattern = new(
				@"Server returned HTTP response code: (?:5\d\d|429)\b|java\.net\.SocketTimeoutException|java\.net\.SocketException: Connection reset|java\.net\.ConnectException|java\.net\.UnknownHostException",
				RegexOptions.Compiled);

			// Maximum number of recent lines kept as a fallback when no specific matcher fired.
			private const int RollingBackstopCapacity = 200;

			private Mode _currentMode = Mode.Normal;
			private readonly List<string> _currentErrorBlock = [];
			private bool _sawWrapperDownloadFrame;

			/// <summary>
			/// True when the Gradle wrapper failed to download the Gradle distribution because of a transient
			/// network/server error, so rerunning the same command is likely to succeed.
			/// </summary>
			public bool IsTransientWrapperDownloadFailure => _sawWrapperDownloadFrame && TransientWrapperDownloadCause != null;
			public string? TransientWrapperDownloadCause { get; private set; }

			public string? FailingTaskName { get; private set; }
			public List<string> WhatWentWrong { get; } = [];
			public List<string> TrySuggestions { get; } = [];
			public List<string> ExceptionTrace { get; } = [];
			public List<List<string>> ErrorBlocks { get; } = [];
			public List<string> FailureBlockRaw { get; } = [];
			public Queue<string> RollingBackstop { get; } = new Queue<string>();

			public void Process(string line)
			{
				if (RollingBackstop.Count >= RollingBackstopCapacity)
				{
					RollingBackstop.Dequeue();
				}
				RollingBackstop.Enqueue(line);

				DetectTransientWrapperDownloadFailure(line);
				Advance(line);
			}

			private void DetectTransientWrapperDownloadFailure(string line)
			{
				if (s_transientNetworkErrorPattern.IsMatch(line))
				{
					TransientWrapperDownloadCause = line.Trim();
					return;
				}

				// Require a wrapper download frame: network errors during dependency resolution inside the build are a
				// different failure and rerunning the whole build for them is not intended here. Order-independent
				// because a "Caused by:" cause line elides shared frames ("... N more") and so follows the wrapper frame.
				if (line.Contains("at org.gradle.wrapper.Download", StringComparison.Ordinal)
					|| line.Contains("at org.gradle.wrapper.Install", StringComparison.Ordinal))
				{
					_sawWrapperDownloadFrame = true;
				}
			}

			private void Advance(string line)
			{
				// Inside the FAILURE: ... BUILD FAILED region, keep a raw copy as a safety net
				// even if our sub-mode parser doesn't recognize every section.
				if (_currentMode == Mode.InFailureBlock
					|| _currentMode == Mode.InWhatWentWrong
					|| _currentMode == Mode.InTry
					|| _currentMode == Mode.InExceptionTrace)
				{
					FailureBlockRaw.Add(line);
				}

				// Terminal markers always close any in-progress block.
				if (line.StartsWith("BUILD FAILED", StringComparison.Ordinal)
					|| line.StartsWith("BUILD SUCCESSFUL", StringComparison.Ordinal))
				{
					FlushCurrentErrorBlock();
					_currentMode = Mode.Normal;
					return;
				}

				switch (_currentMode)
				{
					case Mode.Normal:
						AdvanceNormal(line);
						break;

					case Mode.InCompilerError:
						AdvanceInCompilerError(line);
						break;

					case Mode.InFailureBlock:
						AdvanceInFailureBlock(line);
						break;

					case Mode.InWhatWentWrong:
						AdvanceInWhatWentWrong(line);
						break;

					case Mode.InTry:
						AdvanceInTry(line);
						break;

					case Mode.InExceptionTrace:
						AdvanceInExceptionTrace(line);
						break;

					default:
						break;
				}
			}

			private void AdvanceNormal(string line)
			{
				if (s_javacErrorPattern.IsMatch(line) || s_kotlinErrorPattern.IsMatch(line))
				{
					_currentMode = Mode.InCompilerError;
					_currentErrorBlock.Add(line);
					return;
				}

				Match taskMatch = s_taskFailedPattern.Match(line);
				if (taskMatch.Success)
				{
					// Last-wins: if multiple tasks fail in one invocation, take the most recent one
					// since it is typically the proximate cause reported by Gradle's FAILURE block.
					FailingTaskName = taskMatch.Groups[1].Value;
					return;
				}

				if (line.StartsWith("FAILURE:", StringComparison.Ordinal))
				{
					_currentMode = Mode.InFailureBlock;
					FailureBlockRaw.Add(line);
					return;
				}
			}

			private void AdvanceInCompilerError(string line)
			{
				// Continuation: empty line, or starts with whitespace (source line, caret, required:/found:/reason:/etc.).
				if (line.Length == 0 || Char.IsWhiteSpace(line[0]))
				{
					_currentErrorBlock.Add(line);
					return;
				}

				// End of block. Flush, then re-process this line in Normal mode; it might be the next
				// "<path>:N: error:" line (back-to-back error blocks with no separator), a "> Task ... FAILED"
				// marker, or "FAILURE:" itself.
				FlushCurrentErrorBlock();
				_currentMode = Mode.Normal;
				Advance(line);
			}

			private void AdvanceInFailureBlock(string line)
			{
				if (line.StartsWith("* What went wrong:", StringComparison.Ordinal))
				{
					_currentMode = Mode.InWhatWentWrong;
					return;
				}
				if (line.StartsWith("* Try:", StringComparison.Ordinal))
				{
					_currentMode = Mode.InTry;
					return;
				}
				if (line.StartsWith("* Exception is:", StringComparison.Ordinal))
				{
					_currentMode = Mode.InExceptionTrace;
					return;
				}
				// Other "* Where:" / "* Get more help" sections stay at the FailureBlock level;
				// FailureBlockRaw already captures them.
			}

			private void AdvanceInWhatWentWrong(string line)
			{
				if (line.StartsWith("* ", StringComparison.Ordinal) || line.StartsWith("BUILD ", StringComparison.Ordinal))
				{
					_currentMode = Mode.InFailureBlock;
					Advance(line);
					return;
				}
				WhatWentWrong.Add(line);
			}

			private void AdvanceInTry(string line)
			{
				if (line.StartsWith("* ", StringComparison.Ordinal) || line.StartsWith("BUILD ", StringComparison.Ordinal))
				{
					_currentMode = Mode.InFailureBlock;
					Advance(line);
					return;
				}
				TrySuggestions.Add(line);
			}

			private void AdvanceInExceptionTrace(string line)
			{
				if (line.StartsWith("* ", StringComparison.Ordinal) || line.StartsWith("BUILD ", StringComparison.Ordinal))
				{
					_currentMode = Mode.InFailureBlock;
					Advance(line);
					return;
				}
				ExceptionTrace.Add(line);
			}

			private void FlushCurrentErrorBlock()
			{
				if (_currentErrorBlock.Count == 0)
				{
					return;
				}

				// Trim trailing empty lines from the block.
				while (_currentErrorBlock.Count > 0 && _currentErrorBlock[_currentErrorBlock.Count - 1].Length == 0)
				{
					_currentErrorBlock.RemoveAt(_currentErrorBlock.Count - 1);
				}

				if (_currentErrorBlock.Count > 0)
				{
					ErrorBlocks.Add([.. _currentErrorBlock]);
				}

				_currentErrorBlock.Clear();
			}

			public string BuildPrettyMessage(string workingDirectory, string command, string arguments, string? overrideDesc, int exitCode)
			{
				FlushCurrentErrorBlock();

				StringBuilder sb = new();
				string header = String.IsNullOrEmpty(overrideDesc) ? "Gradle" : overrideDesc;

				sb.AppendLine();
				sb.Append(header);
				sb.Append(" failed (exit code ");
				sb.Append(exitCode);
				sb.AppendLine(")");
				sb.AppendLine();

				sb.AppendLine("Reproduce:");
				sb.Append("  cd \"");
				sb.Append(workingDirectory);
				sb.AppendLine("\"");
				sb.Append("  ");
				sb.Append(command);
				sb.Append(' ');
				sb.AppendLine(arguments);
				sb.AppendLine();

				if (!String.IsNullOrEmpty(FailingTaskName))
				{
					sb.Append("Failing task: ");
					sb.AppendLine(FailingTaskName);
					sb.AppendLine();
				}

				if (WhatWentWrong.Count > 0)
				{
					sb.AppendLine("What went wrong:");
					foreach (string line in WhatWentWrong)
					{
						sb.Append("  ");
						sb.AppendLine(line);
					}
					sb.AppendLine();
				}

				if (ErrorBlocks.Count > 0)
				{
					sb.Append("Compiler errors (");
					sb.Append(ErrorBlocks.Count);
					sb.AppendLine("):");
					sb.AppendLine();
					foreach (List<string> block in ErrorBlocks)
					{
						foreach (string blockLine in block)
						{
							sb.Append("  ");
							sb.AppendLine(blockLine);
						}
						sb.AppendLine();
					}
				}

				if (TrySuggestions.Count > 0)
				{
					sb.AppendLine("Gradle suggestion:");
					foreach (string line in TrySuggestions)
					{
						sb.Append("  ");
						sb.AppendLine(line);
					}
					sb.AppendLine();
				}

				if (ExceptionTrace.Count > 0)
				{
					sb.AppendLine("Exception trace:");
					foreach (string line in ExceptionTrace)
					{
						sb.Append("  ");
						sb.AppendLine(line);
					}
					sb.AppendLine();
				}

				bool hasStructuredOutput = ErrorBlocks.Count > 0
					|| WhatWentWrong.Count > 0
					|| TrySuggestions.Count > 0
					|| ExceptionTrace.Count > 0;

				if (!hasStructuredOutput)
				{
					if (FailureBlockRaw.Count > 0)
					{
						// Gradle emitted a FAILURE: block but our sub-parser didn't recognize any
						// section inside it (e.g. Gradle changed its output format). Dump it raw so
						// the human reading the issue still has the proximate cause.
						sb.AppendLine("Gradle failure output:");
						foreach (string line in FailureBlockRaw)
						{
							sb.Append("  ");
							sb.AppendLine(line);
						}
						sb.AppendLine();
					}
					else
					{
						// No failure markers at all is likely JVM crash, daemon killed, or an
						// unrecognized error format. Surface the rolling backstop so the report
						// is never empty.
						sb.Append("Recent output (last ");
						sb.Append(RollingBackstop.Count);
						sb.AppendLine(" lines):");
						foreach (string line in RollingBackstop)
						{
							sb.Append("  ");
							sb.AppendLine(line);
						}
						sb.AppendLine();
					}
				}

				return sb.ToString();
			}
		}

		static void FilterStdOutErr(DataReceivedEventArgs e, ILogger logger, GradleFailureCapture? capture)
		{
			if (e.Data != null)
			{
				// Capture for failure analysis regardless of display filtering. A "Skip" CSV rule
				// hides the line from the live log, but we still want it in the failure report so
				// licensee-supplied filter rules cannot accidentally mask a real failure.
				capture?.Process(e.Data);

				if (s_activeStdOutFilter != null)
				{
					foreach (FilterOperation filterOp in s_activeStdOutFilter)
					{
						if (e.Data.Contains(filterOp.Condition, StringComparison.Ordinal))
						{
							switch (filterOp.Action)
							{
								case FilterAction.Skip:
									break;

								case FilterAction.Replace:
									logger.LogInformation("{Output}", e.Data.Replace(filterOp.Match, filterOp.ReplaceWith, StringComparison.Ordinal));
									break;

								case FilterAction.Error:
									logger.LogError("{Output}", e.Data.Replace(filterOp.Match, filterOp.ReplaceWith, StringComparison.Ordinal));
									break;

								default:
									break;
							}
							return;
						}
					}
				}
				logger.LogInformation("{Output}", e.Data);
			}
		}

		// The Gradle wrapper does not retry its distribution download, so a brief GitHub outage (e.g. HTTP 504) fails
		// the whole package. Total attempts = delays + 1; worst case adds ~3.5 minutes before giving up.
		private static readonly int[] s_gradleWrapperDownloadRetryDelaysSeconds = [30, 60, 120];

		private static void RunCommandLineProgramWithExceptionAndFiltering(string workingDirectory, string command, string arguments, ILogger logger, string? overrideDesc = null, bool useShellExecute = false)
		{
			// Process Arguments follow windows conventions in .NET Core
			// Which means single quotes ' are not considered quotes.
			// see https://github.com/dotnet/runtime/issues/29857
			// also see UE-102580
			// for rules see https://docs.microsoft.com/en-us/cpp/cpp/main-function-command-line-args
			if (arguments.Contains('\'', StringComparison.Ordinal))
			{
				arguments = arguments.Replace("\"", "\\\"", StringComparison.Ordinal);
				arguments = arguments.Replace('\'', '\"');
			}

			if (overrideDesc == null)
			{
				logger.LogInformation("\nRunning: {Command} {Params}", command, arguments);
			}
			else if (!String.IsNullOrEmpty(overrideDesc))
			{
				logger.LogInformation("{Message}", overrideDesc);
				logger.LogDebug("\nRunning: {Command} {Params}", command, arguments);
			}

			ProcessStartInfo startInfo = new();
			startInfo.WorkingDirectory = workingDirectory;
			startInfo.FileName = command;
			startInfo.Arguments = arguments;
			startInfo.UseShellExecute = useShellExecute;
			startInfo.WindowStyle = ProcessWindowStyle.Minimized;
			startInfo.RedirectStandardInput = true;
			startInfo.RedirectStandardOutput = true;
			startInfo.RedirectStandardError = true;

			for (int attempt = 1; ; attempt++)
			{
				GradleFailureCapture capture = new();

				using Process proc = new();
				proc.StartInfo = startInfo;
				proc.OutputDataReceived += (_, e) => FilterStdOutErr(e, logger, capture);
				proc.ErrorDataReceived += (_, e) => FilterStdOutErr(e, logger, capture);

				proc.Start();
				proc.BeginOutputReadLine();
				proc.BeginErrorReadLine();

				StreamWriter streamIn = proc.StandardInput;
				streamIn.WriteLine("yes");
				streamIn.Close();

				proc.WaitForExit();

				if (proc.ExitCode == 0)
				{
					return;
				}

				string failureMessage = capture.BuildPrettyMessage(workingDirectory, command, arguments, overrideDesc, proc.ExitCode);
				if (!capture.IsTransientWrapperDownloadFailure)
				{
					throw new BuildException(failureMessage);
				}

				if (attempt < s_gradleWrapperDownloadRetryDelaysSeconds.Length + 1)
				{
					int delaySeconds = s_gradleWrapperDownloadRetryDelaysSeconds[attempt - 1];
					logger.LogWarning("Gradle wrapper failed to download the Gradle distribution due to a transient network error ({Cause}); retrying in {DelaySeconds}s (attempt {Attempt}/{MaxAttempts})",
						capture.TransientWrapperDownloadCause, delaySeconds, attempt, s_gradleWrapperDownloadRetryDelaysSeconds.Length + 1);
					Thread.Sleep(TimeSpan.FromSeconds(delaySeconds));
					continue;
				}

				// No separate LogError: BuildException.LogException already logs the message as an error.
				string giveUpMessage = $"Gradle wrapper could not download the Gradle distribution after {attempt} attempts due to a transient network error from the distribution server (last error: {capture.TransientWrapperDownloadCause}). This is usually a temporary GitHub/services.gradle.org outage; retry the build later.";
				throw new BuildException(Environment.NewLine + giveUpMessage + Environment.NewLine + failureMessage);
			}
		}

		private bool CheckApplicationName(string unrealBuildPath, string projectName, out string? applicationDisplayName)
		{
			string stringsXMLPath = Path.Combine(unrealBuildPath, "res/values/strings.xml");

			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "ApplicationDisplayName", out applicationDisplayName);

			// use project name if display name is left blank
			if (String.IsNullOrWhiteSpace(applicationDisplayName))
			{
				applicationDisplayName = projectName;
			}

			// replace escaped characters (note: changes &# pattern before &, then patches back to allow escaped character codes in the string)
			applicationDisplayName = applicationDisplayName
				.Replace("&#", "$@#$", StringComparison.Ordinal)
				.Replace("&", "&amp;", StringComparison.Ordinal)
				.Replace("'", "\\'", StringComparison.Ordinal)
				.Replace("\"", "\\\"", StringComparison.Ordinal)
				.Replace("<", "&lt;", StringComparison.Ordinal)
				.Replace(">", "&gt;", StringComparison.Ordinal)
				.Replace("$@#$", "&#", StringComparison.Ordinal);

			// if it doesn't exist, need to repackage
			if (!File.Exists(stringsXMLPath))
			{
				return true;
			}

			// read it and see if needs to be updated
			string contents = File.ReadAllText(stringsXMLPath);

			// find the key
			string appNameTag = "<string name=\"app_name\">";
			int keyIndex = contents.IndexOf(appNameTag, StringComparison.Ordinal);

			// if doesn't exist, need to repackage
			if (keyIndex < 0)
			{
				return true;
			}

			// get the current value
			keyIndex += appNameTag.Length;
			int tagEnd = contents.IndexOf("</string>", keyIndex, StringComparison.Ordinal);
			if (tagEnd < 0)
			{
				return true;
			}
			string currentApplicationName = contents.Substring(keyIndex, tagEnd - keyIndex);

			// no need to do anything if matches
			if (currentApplicationName == applicationDisplayName)
			{
				// name matches, no need to force a repackage
				return false;
			}

			// need to repackage
			return true;
		}

		private string GetAllBuildSettings(AndroidToolChain toolChain, UnrealPluginLanguage upl, bool forDistribution, bool makeSeparateApks, bool packageDataInsideApk,
			bool disableVerifyOBBOnStartUp, bool useExternalFilesDir, bool enableBundle, bool dontBundleLibrariesInAPK, bool usesZenStreaming, IoHash templatesHashCode,
			bool requiresOBB)
		{
			// make the settings string - this will be char by char compared against last time
			StringBuilder currentSettings = new();
			currentSettings.AppendLine(String.Format("NDKROOT={0}", Environment.GetEnvironmentVariable("NDKROOT")));
			currentSettings.AppendLine(String.Format("ANDROID_HOME={0}", Environment.GetEnvironmentVariable("ANDROID_HOME")));
			currentSettings.AppendLine(String.Format("JAVA_HOME={0}", Environment.GetEnvironmentVariable("JAVA_HOME")));
			currentSettings.AppendLine(String.Format("NDKVersion={0}", toolChain.GetNdkApiLevel()));
			currentSettings.AppendLine(String.Format("SDKVersion={0}", GetSdkApiLevel(toolChain)));
			currentSettings.AppendLine(String.Format("bForDistribution={0}", forDistribution));
			currentSettings.AppendLine(String.Format("bMakeSeparateApks={0}", makeSeparateApks));
			currentSettings.AppendLine(String.Format("bPackageDataInsideApk={0}", packageDataInsideApk));
			currentSettings.AppendLine(String.Format("bDisableVerifyOBBOnStartUp={0}", disableVerifyOBBOnStartUp));
			currentSettings.AppendLine(String.Format("bUseExternalFilesDir={0}", useExternalFilesDir));
			currentSettings.AppendLine(String.Format("UPLHashCode={0}", _uplHashCode));
			currentSettings.AppendLine(String.Format("TemplatesHashCode={0}", templatesHashCode));
			currentSettings.AppendLine(String.Format("bEnableBundle={0}", enableBundle));
			currentSettings.AppendLine(String.Format("bDontBundleLibrariesInAPK={0}", dontBundleLibrariesInAPK));
			currentSettings.AppendLine(String.Format("bUsesZenStreaming={0}", usesZenStreaming));
			currentSettings.AppendLine(String.Format("bNoObbs={0}", NoObbs));
			currentSettings.AppendLine(String.Format("bRequiresOBB={0}", requiresOBB));

			// UPL reads config plugin keys that registerBuildSettings does not list, so any edit of their inis repackages
			foreach (DirectoryReference pluginDirectory in _configPluginDirectories)
			{
				foreach (DirectoryReference configDirectory in new[] { DirectoryReference.Combine(pluginDirectory, "Config"), DirectoryReference.Combine(pluginDirectory, "Config", "Android") })
				{
					if (DirectoryReference.Exists(configDirectory))
					{
						foreach (FileReference iniFile in DirectoryReference.EnumerateFiles(configDirectory, "*.ini"))
						{
							currentSettings.AppendLine(String.Format("AndroidConfigPlugin:{0}={1}", iniFile, ContentHash.MD5(iniFile)));
						}
					}
				}
			}

			// all AndroidRuntimeSettings ini settings in here
			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
			ConfigHierarchySection section = ini.FindSection("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings");
			if (section != null)
			{
				foreach (string key in section.KeyNames)
				{
					// filter out NDK and SDK override since actual resolved versions already written above
					if (key.Equals("SDKAPILevelOverride", StringComparison.Ordinal) || key.Equals("NDKAPILevelOverride", StringComparison.Ordinal))
					{
						continue;
					}

					if (section.TryGetValues(key, out IReadOnlyList<string>? values))
					{
						foreach (string value in values)
						{
							currentSettings.AppendLine(String.Format("{0}={1}", key, value));
						}
					}
				}
			}

			section = ini.FindSection("/Script/AndroidPlatformEditor.AndroidSDKSettings");
			if (section != null)
			{
				foreach (string key in section.KeyNames)
				{
					// filter out NDK and SDK levels since actual resolved versions already written above
					if (key.Equals("SDKAPILevel", StringComparison.Ordinal) || key.Equals("NDKAPILevel", StringComparison.Ordinal))
					{
						continue;
					}

					if (section.TryGetValues(key, out IReadOnlyList<string>? values))
					{
						foreach (string value in values)
						{
							currentSettings.AppendLine(String.Format("{0}={1}", key, value));
						}
					}
				}
			}

			foreach (UnrealArch arch in _architectures!.Architectures)
			{
				currentSettings.AppendFormat("Arch={0}{1}", arch, Environment.NewLine);
			}

			// Modifying some settings in the GameMapsSettings could trigger the OBB regeneration
			// and make the cached OBBData.java mismatch to the actually data. 
			// So we insert the relevant keys into CurrentSettings to capture the change, to
			// enforce the refreshing of Android java codes
			section = ini.FindSection("/Script/EngineSettings.GameMapsSettings");
			if (section != null)
			{
				foreach (string key in section.KeyNames)
				{
					if (!key.Equals("GameDefaultMap", StringComparison.Ordinal) &&
						!key.Equals("GlobalDefaultGameMode", StringComparison.Ordinal))
					{
						continue;
					}

					if (section.TryGetValues(key, out IReadOnlyList<string>? values))
					{
						foreach (string value in values)
						{
							currentSettings.AppendLine(String.Format("{0}={1}", key, value));
						}
					}
				}
			}

			// get a list of the ini settings in UPL files that may affect the build
			// architecture doesn't matter here since this node does not use init logic
			string uplBuildSettings = upl.ProcessPluginNode(GetNDKArch(_architectures.Architectures[0]), "registerBuildSettings", "");
			foreach (string line in uplBuildSettings.Split('\n', StringSplitOptions.RemoveEmptyEntries))
			{
				string sectionName = line.Trim();

				// needed keys are provided in [ ] separated by commas
				string[]? neededKeys = null;
				int keyIndex = sectionName.IndexOf('[', StringComparison.Ordinal);
				if (keyIndex > 0)
				{
					string keyList = sectionName.Substring(keyIndex + 1);
					sectionName = sectionName.Substring(0, keyIndex);
					int closeIndex = keyList.IndexOf(']', StringComparison.Ordinal);
					if (closeIndex > 1)
					{
						neededKeys = keyList.Substring(0, closeIndex).Split(',', StringSplitOptions.RemoveEmptyEntries);
						if (neededKeys.Length == 0)
						{
							neededKeys = null;
						}
					}
				}

				// write the values for the requested keys (or all if none specified)
				section = ini.FindSection(sectionName);
				if (section != null)
				{
					foreach (string key in section.KeyNames)
					{
						if (neededKeys != null && !neededKeys.Contains(key))
						{
							continue;
						}
						if (section.TryGetValues(key, out IReadOnlyList<string>? values))
						{
							foreach (string value in values)
							{
								currentSettings.AppendLine(String.Format("{0}:{1}={2}", sectionName, key, value));
							}
						}
					}
				}
			}

			return currentSettings.ToString();
		}

		private bool CheckDependencies(UnrealArchitectures architectures, string projectName, string projectDirectory, string intermediateAndroidPath,
			string unrealBuildFilesPath, string gameBuildFilesPath, List<string> settingsFiles, string cookFlavor,
			string outputPath, bool makeSeparateApks, bool packageDataInsideApk, bool dontBundleLibrariesInAPK)
		{
			// check all input files (.so, java files, .ini files, etc)
			bool allInputsCurrent = true;
			foreach (UnrealArch arch in architectures.Architectures)
			{
				string sourceSOName = AndroidToolChain.InlineArchName(outputPath, arch);
				// if the source binary was UnrealGame, replace it with the new project name, when re-packaging a binary only build
				string apkFilename = Path.GetFileNameWithoutExtension(outputPath).Replace("UnrealGame", projectName, StringComparison.Ordinal);
				string destApkName = Path.Combine(projectDirectory, "Binaries/Android/") + apkFilename + ".apk";

				// if we making multiple Apks, we need to put the architecture into the name
				if (makeSeparateApks)
				{
					destApkName = AndroidToolChain.InlineArchName(destApkName, arch);
				}

				List<string> inputFiles = [];
				// check to see if the libUnreal.so is out of date before trying the slow make apk process
				if (!dontBundleLibrariesInAPK)
				{
					inputFiles.Add(sourceSOName);
				}

				// add all files in jni and libs subfolders
				foreach (string? soDirName in new[] { "jni", "libs" })
				{
					string soDirPath = Path.Combine(intermediateAndroidPath, s_archRemapping[GetNDKArch(arch)], soDirName, GetNDKArch(arch));
					if (Directory.Exists(soDirPath))
					{
						IEnumerable<string> files = Directory.EnumerateFiles(soDirPath, "*.*", SearchOption.AllDirectories);
						inputFiles.AddRange(files);
					}
				}

				// add all Engine and Project build files to be safe
				inputFiles.AddRange(Directory.EnumerateFiles(unrealBuildFilesPath, "*.*", SearchOption.AllDirectories));
				if (Directory.Exists(gameBuildFilesPath))
				{
					inputFiles.AddRange(Directory.EnumerateFiles(gameBuildFilesPath, "*.*", SearchOption.AllDirectories));
				}

				// make sure changed java files will rebuild apk
				inputFiles.AddRange(settingsFiles);

				// rebuild if .pak files exist for OBB in APK case
				if (!NoObbs && packageDataInsideApk)
				{
					string pakFileLocation = projectDirectory + "/Saved/StagedBuilds/Android" + cookFlavor + "/" + projectName + "/Content/Paks";
					if (Directory.Exists(pakFileLocation))
					{
						IEnumerable<string> pakFiles = Directory.EnumerateFiles(pakFileLocation, "*.pak", SearchOption.TopDirectoryOnly);
						foreach (string name in pakFiles)
						{
							inputFiles.Add(name);
						}
					}
				}

				// look for any newer input file
				DateTime apkTime = File.GetLastWriteTimeUtc(destApkName);
				foreach (string inputFileName in inputFiles)
				{
					if (File.Exists(inputFileName))
					{
						// skip .log files
						if (Path.GetExtension(inputFileName) == ".log")
						{
							continue;
						}
						DateTime inputFileTime = File.GetLastWriteTimeUtc(inputFileName);
						if (inputFileTime.CompareTo(apkTime) > 0)
						{
							allInputsCurrent = false;
							Logger.LogInformation("{DestApkName} is out of date due to newer input file {InputFileName}", destApkName, inputFileName);
						}
					}
				}
			}

			return allInputsCurrent;
		}

		private static int ConvertDepthBufferIniValue(string iniValue)
		{
			switch (iniValue.ToUpperInvariant())
			{
				case "BITS16":
					return 16;
				case "BITS24":
					return 24;
				case "BITS32":
					return 32;
				default:
					return 0;
			}
		}

		private static string ConvertOrientationIniValue(string iniValue)
		{
			switch (iniValue.ToUpperInvariant())
			{
				case "PORTRAIT":
					return "portrait";
				case "REVERSEPORTRAIT":
					return "reversePortrait";
				case "SENSORPORTRAIT":
					return "sensorPortrait";
				case "LANDSCAPE":
					return "landscape";
				case "REVERSELANDSCAPE":
					return "reverseLandscape";
				case "SENSORLANDSCAPE":
					return "sensorLandscape";
				case "SENSOR":
					return "sensor";
				case "FULLSENSOR":
					return "fullSensor";
				default:
					return "landscape";
			}
		}

		private string GetOrientation(string ndkArch)
		{
			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
			string orientation;
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "Orientation", out orientation);

			// check for UPL override
			string orientationOverride = _upl!.ProcessPluginNode(ndkArch, "orientationOverride", "");
			if (!String.IsNullOrEmpty(orientationOverride))
			{
				orientation = orientationOverride;
			}

			return ConvertOrientationIniValue(orientation);
		}

		private void DetermineScreenOrientationRequirements(string arch, out bool needPortrait, out bool needLandscape)
		{
			needLandscape = false;
			needPortrait = false;

			switch (GetOrientation(arch).ToUpperInvariant())
			{
				case "PORTRAIT":
					needPortrait = true;
					break;
				case "REVERSEPORTRAIT":
					needPortrait = true;
					break;
				case "SENSORPORTRAIT":
					needPortrait = true;
					break;

				case "LANDSCAPE":
					needLandscape = true;
					break;
				case "REVERSELANDSCAPE":
					needLandscape = true;
					break;
				case "SENSORLANDSCAPE":
					needLandscape = true;
					break;

				case "SENSOR":
					needPortrait = true;
					needLandscape = true;
					break;
				case "FULLSENSOR":
					needPortrait = true;
					needLandscape = true;
					break;

				default:
					needPortrait = true;
					needLandscape = true;
					break;
			}
		}

		private void PickDownloaderScreenOrientation(string unrealBuildPath, bool needPortrait, bool needLandscape)
		{
			// Remove unused downloader_progress.xml to prevent missing resource
			if (!needPortrait)
			{
				string layoutPath = unrealBuildPath + "/res/layout-port/downloader_progress.xml";
				SafeDeleteFile(layoutPath);
			}
			if (!needLandscape)
			{
				string layoutPath = unrealBuildPath + "/res/layout-land/downloader_progress.xml";
				SafeDeleteFile(layoutPath);
			}

			// Loop through each of the resolutions (only /res/drawable/ is required, others are optional)
			string[] resolutions = ["/res/drawable/", "/res/drawable-ldpi/", "/res/drawable-mdpi/", "/res/drawable-hdpi/", "/res/drawable-xhdpi/"];
			foreach (string resolutionPath in resolutions)
			{
				string portraitFilename = unrealBuildPath + resolutionPath + "downloadimagev.png";
				if (needPortrait)
				{
					if (!File.Exists(portraitFilename) && (resolutionPath == "/res/drawable/"))
					{
						Logger.LogWarning("Warning: Downloader screen source image {PortraitFilename} not available, downloader screen will not function properly!", portraitFilename);
					}
				}
				else
				{
					// Remove unused image
					SafeDeleteFile(portraitFilename);
				}

				string landscapeFilename = unrealBuildPath + resolutionPath + "downloadimageh.png";
				if (needLandscape)
				{
					if (!File.Exists(landscapeFilename) && (resolutionPath == "/res/drawable/"))
					{
						Logger.LogWarning("Warning: Downloader screen source image {LandscapeFilename} not available, downloader screen will not function properly!", landscapeFilename);
					}
				}
				else
				{
					// Remove unused image
					SafeDeleteFile(landscapeFilename);
				}
			}
		}

		private void PickSplashScreenOrientation(string cookFlavor, string unrealBuildPath, bool needPortrait, bool needLandscape)
		{
			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bShowLaunchImage", out bool showLaunchImage);
			bool packageForMetaQuest = IsPackagingForMetaQuest(cookFlavor, ini);

			//override the parameters if we are not showing a launch image or are packaging for Meta Quest
			if (packageForMetaQuest || !showLaunchImage)
			{
				needPortrait = needLandscape = false;
			}

			// Remove unused styles.xml to prevent missing resource
			if (!needPortrait)
			{
				string stylesPath = unrealBuildPath + "/res/values-port/styles.xml";
				SafeDeleteFile(stylesPath);
			}
			if (!needLandscape)
			{
				string stylesPath = unrealBuildPath + "/res/values-land/styles.xml";
				SafeDeleteFile(stylesPath);
			}

			if (packageForMetaQuest)
			{
				string landscapeFilename = unrealBuildPath + "/res/drawable/" + "splashscreen_landscape.png";
				string oculusSplashTargetPath = unrealBuildPath + "/assets/vr_splash.png";

				if (showLaunchImage)
				{
					if (!File.Exists(landscapeFilename))
					{
						Logger.LogWarning("Warning: Landscape splash screen source image {LandscapeFilename} not available, Oculus splash screen will not function properly!", landscapeFilename);
					}
					else if (FilesAreDifferent(landscapeFilename, oculusSplashTargetPath))
					{
						SafeDeleteFile(oculusSplashTargetPath);
						MakeDirectoryIfRequired(oculusSplashTargetPath);
						File.Copy(landscapeFilename, oculusSplashTargetPath, true);
						File.SetLastWriteTimeUtc(oculusSplashTargetPath, File.GetLastWriteTimeUtc(landscapeFilename));
						Logger.LogInformation("Copying {LandscapeFilename} to {OculusSplashTargetPath} for Oculus splash", landscapeFilename, oculusSplashTargetPath);
					}
				}
				else
				{
					// Remove unused image
					SafeDeleteFile(oculusSplashTargetPath);
				}
			}

			// Loop through each of the resolutions (only /res/drawable/ is required, others are optional)
			string[] resolutions = ["/res/drawable/", "/res/drawable-ldpi/", "/res/drawable-mdpi/", "/res/drawable-hdpi/", "/res/drawable-xhdpi/"];
			foreach (string resolutionPath in resolutions)
			{
				string portraitFilename = unrealBuildPath + resolutionPath + "splashscreen_portrait.png";
				if (needPortrait)
				{
					if (!File.Exists(portraitFilename) && (resolutionPath == "/res/drawable/"))
					{
						Logger.LogWarning("Warning: Splash screen source image {PortraitFilename} not available, splash screen will not function properly!", portraitFilename);
					}
				}
				else
				{
					// Remove unused image
					SafeDeleteFile(portraitFilename);

					// Remove optional extended resource
					string portraitXmlFilename = unrealBuildPath + resolutionPath + "splashscreen_p.xml";
					SafeDeleteFile(portraitXmlFilename);
				}

				string landscapeFilename = unrealBuildPath + resolutionPath + "splashscreen_landscape.png";
				if (needLandscape)
				{
					if (!File.Exists(landscapeFilename) && (resolutionPath == "/res/drawable/"))
					{
						Logger.LogWarning("Warning: Splash screen source image {LandscapeFilename} not available, splash screen will not function properly!", landscapeFilename);
					}
				}
				else
				{
					// Remove unused image
					SafeDeleteFile(landscapeFilename);

					// Remove optional extended resource
					string landscapeXmlFilename = unrealBuildPath + resolutionPath + "splashscreen_l.xml";
					SafeDeleteFile(landscapeXmlFilename);
				}
			}
		}

		private string? _cachedPackageName = null;

		private static bool IsLetter(char input)
		{
			return (input >= 'A' && input <= 'Z') || (input >= 'a' && input <= 'z');
		}

		private static bool IsDigit(char input)
		{
			return (input >= '0' && input <= '9');
		}

		private string GetPackageName(string projectName)
		{
			if (_cachedPackageName == null)
			{
				ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
				string packageName;
				ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "PackageName", out packageName);

				if (packageName.Contains("[PROJECT]", StringComparison.Ordinal))
				{
					// project name must start with a letter
					if (!IsLetter(projectName[0]))
					{
						throw new BuildException("Package name segments must all start with a letter. Please replace [PROJECT] with a valid name");
					}

					// hyphens not allowed so change them to underscores in project name
					if (projectName.Contains('-', StringComparison.Ordinal))
					{
						Trace.TraceWarning("Project name contained hyphens, converted to underscore");
						projectName = projectName.Replace("-", "_", StringComparison.Ordinal);
					}

					// check for special characters
					for (int index = 0; index < projectName.Length; index++)
					{
						char c = projectName[index];
						if (c != '.' && c != '_' && !IsDigit(c) && !IsLetter(c))
						{
							throw new BuildException("Project name contains illegal characters (only letters, numbers, and underscore allowed); please replace [PROJECT] with a valid name");
						}
					}

					packageName = packageName.Replace("[PROJECT]", projectName, StringComparison.Ordinal);
				}

				// verify minimum number of segments
				string[] packageParts = packageName.Split('.');
				int sectionCount = packageParts.Length;
				if (sectionCount < 2)
				{
					throw new BuildException("Package name must have at least 2 segments separated by periods (ex. com.projectname, not projectname); please change in Android Project Settings. Currently set to '" + packageName + "'");
				}

				// hyphens not allowed
				if (packageName.Contains('-', StringComparison.Ordinal))
				{
					throw new BuildException("Package names may not contain hyphens; please change in Android Project Settings. Currently set to '" + packageName + "'");
				}

				// do not allow special characters
				for (int index = 0; index < packageName.Length; index++)
				{
					char c = packageName[index];
					if (c != '.' && c != '_' && !IsDigit(c) && !IsLetter(c))
					{
						throw new BuildException("Package name contains illegal characters (only letters, numbers, and underscore allowed); please change in Android Project Settings. Currently set to '" + packageName + "'");
					}
				}

				// validate each segment
				for (int index = 0; index < sectionCount; index++)
				{
					if (packageParts[index].Length < 1)
					{
						throw new BuildException("Package name segments must have at least one letter; please change in Android Project Settings. Currently set to '" + packageName + "'");
					}

					if (!IsLetter(packageParts[index][0]))
					{
						throw new BuildException("Package name segments must start with a letter; please change in Android Project Settings. Currently set to '" + packageName + "'");
					}

					// cannot use Java reserved keywords
					foreach (string keyword in s_javaReservedKeywords)
					{
						if (packageParts[index] == keyword)
						{
							throw new BuildException("Package name segments must not be a Java reserved keyword (" + keyword + "); please change in Android Project Settings. Currently set to '" + packageName + "'");
						}
					}
				}

				Logger.LogInformation("Using package name: '{PackageName}'", packageName);
				_cachedPackageName = packageName;
			}

			return _cachedPackageName;
		}

		private string GetPublicKey()
		{
			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "GooglePlayLicenseKey", out string playLicenseKey);
			return playLicenseKey;
		}

		private bool _haveReadEngineVersion = false;
		private string _engineMajorVersion = "4";
		private string _engineMinorVersion = "0";
		private string _enginePatchVersion = "0";
		private string _engineChangelist = "0";
		private string? _engineBranch = "UE";

		private string ReadEngineVersion()
		{
			if (!_haveReadEngineVersion)
			{
				ReadOnlyBuildVersion version = ReadOnlyBuildVersion.Current;

				_engineMajorVersion = version.MajorVersion.ToString();
				_engineMinorVersion = version.MinorVersion.ToString();
				_enginePatchVersion = version.PatchVersion.ToString();
				_engineChangelist = version.Changelist.ToString();
				_engineBranch = version.BranchName;

				_haveReadEngineVersion = true;
			}

			return _engineMajorVersion + "." + _engineMinorVersion + "." + _enginePatchVersion;
		}

		[SuppressMessage("Maintainability", "CA1505:Avoid unmaintainable code", Justification = "@TODO Refactor into smaller methods")]
		private string GenerateManifest(AndroidToolChain toolChain, string projectName, TargetType inTargetType, bool isForDistribution, bool packageDataInsideApk, string gameBuildFilesPath, bool hasOBBFiles, bool disableVerifyOBBOnStartUp, UnrealArch unrealArch, string cookFlavor, bool useExternalFilesDir, string configuration, int sdkLevelInt, bool isEmbedded, bool enableBundle, bool usesZenStreaming)
		{
			// Read the engine version
			string engineVersion = ReadEngineVersion();

			int storeVersion = GetStoreVersion(unrealArch);

			string arch = GetNDKArch(unrealArch);
			GetMinTargetSDKVersions(toolChain, _upl!, arch, enableBundle, out int minSDKVersion, out int targetSDKVersion, out _);

			// get project version from ini
			ConfigHierarchy gameIni = GetConfigCacheIni(ConfigHierarchyType.Game);
			string projectVersion;
			gameIni.GetString("/Script/EngineSettings.GeneralProjectSettings", "ProjectVersion", out projectVersion);

			// ini file to get settings from
			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
			// Discard result but call the method for the logging side-effects to preserve previous behaviour.
			_ = GetPackageName(projectName);
			string versionDisplayName = GetVersionDisplayName(isEmbedded);
			string depthBufferPreference;
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "DepthBufferPreference", out depthBufferPreference);
			float minAspectRatioValue;
			if (!ini.TryGetValue("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "MinAspectRatio", out minAspectRatioValue))
			{
				minAspectRatioValue = 0.0f;
			}
			float maxAspectRatioValue;
			if (!ini.TryGetValue("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "MaxAspectRatio", out maxAspectRatioValue))
			{
				maxAspectRatioValue = 2.4f;
			}
			string orientation = ConvertOrientationIniValue(GetOrientation(arch));
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bFullScreen", out bool enableFullScreen);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bUseDisplayCutout", out bool useDisplayCutout);
			if (!ini.TryGetValue("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "VirtualKeyboardInputFadeInMs", out int virtualKeyboardInputFadeInMs))
			{
				virtualKeyboardInputFadeInMs = 100;
			}
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "RoundedEdgeSafeZone", out string roundedEdgeSafeZone);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bAllowResizing", out bool allowResizing);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bSupportSizeChanges", out bool supportSizeChanges);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bRestoreNotificationsOnReboot", out bool restoreNotificationsOnReboot);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bReacquireAudioFocusOnResume", out bool reacquireAudioFocusOnResume);
			ini.GetArray("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "ExtraManifestNodeTags", out List<string>? extraManifestNodeTags);
			ini.GetArray("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "ExtraApplicationNodeTags", out List<string>? extraApplicationNodeTags);
			ini.GetArray("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "ExtraActivityNodeTags", out List<string>? extraActivityNodeTags);
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "ExtraActivitySettings", out string extraActivitySettings);
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "ExtraApplicationSettings", out string extraApplicationSettings);
			ini.GetArray("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "ExtraPermissions", out List<string>? extraPermissions);
			bool packageForMetaQuest = IsPackagingForMetaQuest(cookFlavor, ini);
			ini.GetBool("OnlineSubsystemGooglePlay.Store", "bSupportsInAppPurchasing", out bool enableIAP);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bShowLaunchImage", out bool showLaunchImage);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bSupportAdMob", out bool supportAdMob);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bValidateTextureFormats", out bool validateTextureFormats);

			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bBuildForES31", out bool buildForES31);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bSupportsVulkan", out bool supportsVulkan);

			ini.GetInt32("/Script/Engine.RendererSettings", "r.Mobile.PropagateAlpha", out int propagateAlpha);

			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bAllowIMU", out bool allowIMU);

			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bPublicLogFiles", out bool publicLogFiles);
			if (!useExternalFilesDir)
			{
				publicLogFiles = false;
			}

			string installLocation;
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "InstallLocation", out installLocation);
			switch (installLocation.ToUpperInvariant())
			{
				case "PREFEREXTERNAL":
					installLocation = "preferExternal";
					break;
				case "AUTO":
					installLocation = "auto";
					break;
				default:
					installLocation = "internalOnly";
					break;
			}

			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bEnableMulticastSupport", out bool enableMulticastSupport);

			ini.GetBool("/Script/AndroidSingleInstanceServiceEditor.AndroidSingleInstanceServiceRuntimeSettings", "bEnableASISPlugin", out bool asisEnabled);

			// only apply density to configChanges if using android-24 or higher and minimum sdk is 17
			bool addDensity = (sdkLevelInt >= 24) && (minSDKVersion >= 17);

			// disable Meta Quest if not supported platform (in this case only arm64 for now)
			if (unrealArch != UnrealArch.Arm64)
			{
				if (packageForMetaQuest)
				{
					Logger.LogInformation("Disabling Package For Meta Quest for unsupported architecture {UnrealArch}", unrealArch);
					packageForMetaQuest = false;
				}
			}

			// disable splash screen for Meta Quest (for now)
			if (packageForMetaQuest)
			{
				if (showLaunchImage)
				{
					Logger.LogInformation("Disabling Show Launch Image for Meta Quest enabled application");
					showLaunchImage = false;
				}
			}

			// Plugin APLs inject dangerous perms into the GameActivity.StartupPermissions meta-data, and SplashActivity.java is its only consumer; emit it on Meta Quest (launch image stays suppressed) so those perms are requested before GameActivity.
			bool emitPermissionSplash = packageForMetaQuest;

			//figure out the app type
			string appType = inTargetType == TargetType.Game ? "" : inTargetType.ToString();
			if (cookFlavor.EndsWith("Client", StringComparison.Ordinal))
			{
				cookFlavor = cookFlavor.Substring(0, cookFlavor.Length - 6);
			}
			if (cookFlavor.EndsWith("Server", StringComparison.Ordinal))
			{
				cookFlavor = cookFlavor.Substring(0, cookFlavor.Length - 6);
			}

			//figure out which texture compressions are supported
			bool etc2Enabled, dxtEnabled, astcEnabled;
			etc2Enabled = dxtEnabled = astcEnabled = false;
			if (cookFlavor.Length < 1)
			{
				//All values supported
				etc2Enabled = dxtEnabled = astcEnabled = true;
			}
			else
			{
				switch (cookFlavor)
				{
					case "_Multi":
						//need to check ini to determine which are supported
						ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bMultiTargetFormat_ETC2", out etc2Enabled);
						ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bMultiTargetFormat_DXT", out dxtEnabled);
						ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bMultiTargetFormat_ASTC", out astcEnabled);
						break;
					case "_ETC2":
						etc2Enabled = true;
						break;
					case "_DXT":
						dxtEnabled = true;
						break;
					case "_ASTC":
					case "_OpenXR":
						astcEnabled = true;
						break;
					default:
						Logger.LogWarning("Invalid or unknown CookFlavor used in GenerateManifest: {CookFlavor}", cookFlavor);
						break;
				}
			}
			bool supportingAllTextureFormats = etc2Enabled && dxtEnabled && astcEnabled;

			// If it is only ETC2 we need to skip adding the texture format filtering and instead use ES 3.0 as minimum version (it requires ETC2)
			bool onlyETC2Enabled = (etc2Enabled && !(dxtEnabled || astcEnabled));

			string cookedFlavors = (etc2Enabled ? "ETC2," : "") +
									(dxtEnabled ? "DXT," : "") +
									(astcEnabled ? "ASTC," : "");
			cookedFlavors = (String.IsNullOrEmpty(cookedFlavors)) ? "" : cookedFlavors.Substring(0, cookedFlavors.Length - 1);

			StringBuilder text = new();
			text.AppendLine(XML_HEADER);
			text.AppendLine($"<manifest {String.Join(" ", _upl!.GetNamespaces())}");

			if (extraManifestNodeTags != null)
			{
				foreach (string line in extraManifestNodeTags)
				{
					text.AppendLine("          " + line);
				}
			}
			text.AppendLine(String.Format("          android:installLocation=\"{0}\"", installLocation));
			text.AppendLine(String.Format("          android:versionCode=\"{0}\"", storeVersion));
			text.AppendLine(String.Format("          android:versionName=\"{0}\">", versionDisplayName));

			text.AppendLine("");

			if (targetSDKVersion >= 30)
			{
				text.AppendLine("\t<queries>");
				text.AppendLine("\t\t<intent>");
				text.AppendLine("\t\t\t<action android:name=\"android.intent.action.VIEW\" />");
				text.AppendLine("\t\t\t<category android:name=\"android.intent.category.BROWSABLE\" />");
				text.AppendLine("\t\t\t<data android:scheme=\"http\" />");
				text.AppendLine("\t\t</intent>");
				text.AppendLine("\t\t<intent>");
				text.AppendLine("\t\t\t<action android:name=\"android.intent.action.VIEW\" />");
				text.AppendLine("\t\t\t<category android:name=\"android.intent.category.BROWSABLE\" />");
				text.AppendLine("\t\t\t<data android:scheme=\"https\" />");
				text.AppendLine("\t\t</intent>");
				text.AppendLine("\t</queries>");
			}

			text.AppendLine("\t<!-- Application Definition -->");
			text.AppendLine("\t<application android:label=\"@string/app_name\"");
			text.AppendLine("\t             android:icon=\"@drawable/icon\"");
			
			bool requestedLegacyExternalStorage = false;
			if (extraApplicationNodeTags != null)
			{
				foreach (string line in extraApplicationNodeTags)
				{
					if (line.Contains("requestLegacyExternalStorage", StringComparison.Ordinal))
					{
						requestedLegacyExternalStorage = true;
					}
					text.AppendLine("\t             " + line);
				}
			}
			text.AppendLine("\t             android:hardwareAccelerated=\"true\"");
			text.AppendLine("\t				android:name=\"com.epicgames.unreal.GameApplication\"");
			if (!isForDistribution && sdkLevelInt >= 29 && !requestedLegacyExternalStorage)
			{
				// work around scoped storage for non-distribution for SDK 29; add to ExtraApplicationNodeTags if you need it for distribution
				text.AppendLine("\t				android:requestLegacyExternalStorage=\"true\"");
			}

			if (targetSDKVersion >= 36)
			{
				// opt out of new back button behavior for now
				text.AppendLine("\t             android:enableOnBackInvokedCallback=\"false\"");
			}

			// Max supported aspect ratio
			string maxAspectRatioString = maxAspectRatioValue.ToString("f", System.Globalization.CultureInfo.InvariantCulture);
			if (targetSDKVersion >= 29)
			{
				if(minAspectRatioValue > 0.0)
				{
					string minAspectRatioString = minAspectRatioValue.ToString("f", System.Globalization.CultureInfo.InvariantCulture);
					text.AppendLine(String.Format("\t\t\tandroid:minAspectRatio=\"{0}\"", minAspectRatioString));
				}
				text.AppendLine(String.Format("\t\t\tandroid:maxAspectRatio=\"{0}\"", maxAspectRatioString));
			}
			text.AppendLine("\t             android:hasCode=\"true\">");
			// Quest gets the black base theme so the permission SplashActivity shows no 2D image; the compositor splash is the VR launch visual.
			string splashScreenTheme = showLaunchImage ? "@style/UnrealSplashTheme" : "@style/UnrealBaseTheme";
			if (showLaunchImage || emitPermissionSplash)
			{
				// normal application settings
				text.AppendLine("\t\t<activity android:name=\"com.epicgames.unreal.SplashActivity\"");
				text.AppendLine("\t\t          android:exported=\"true\"");
				text.AppendLine("\t\t          android:label=\"@string/app_name\"");
				text.AppendLine(String.Format("\t\t          android:theme=\"{0}\"", splashScreenTheme));
				text.AppendLine("\t\t          android:launchMode=\"singleTask\"");
				if (sdkLevelInt >= 24)
				{
					text.AppendLine("\t\t          android:resizeableActivity=\"{0}\"", allowResizing ? "true" : "false");
				}
				text.AppendLine(String.Format("\t\t          android:screenOrientation=\"{0}\"", orientation));
				text.AppendLine(String.Format("\t\t          android:debuggable=\"{0}\">", isForDistribution ? "false" : "true"));
				if (!asisEnabled)
				{
					text.AppendLine("\t\t\t<intent-filter>");
					text.AppendLine("\t\t\t\t<action android:name=\"android.intent.action.MAIN\" />");
					text.AppendLine(String.Format("\t\t\t\t<category android:name=\"android.intent.category.LAUNCHER\" />"));
					text.AppendLine("\t\t\t</intent-filter>");
				}
				text.AppendLine("\t\t</activity>");
				text.AppendLine("\t\t<activity android:name=\"com.epicgames.unreal.GameActivity\"");
				text.AppendLine("\t\t          android:exported=\"true\"");
				text.AppendLine("\t\t          android:label=\"@string/app_name\"");
				text.AppendLine(String.Format("\t\t          android:theme=\"{0}\"", splashScreenTheme));
				text.AppendLine(addDensity ? "\t\t          android:configChanges=\"mcc|mnc|uiMode|density|screenSize|smallestScreenSize|screenLayout|orientation|keyboardHidden|keyboard|navigation|touchscreen|locale|fontScale|layoutDirection\""
											: "\t\t          android:configChanges=\"mcc|mnc|uiMode|screenSize|smallestScreenSize|screenLayout|orientation|keyboardHidden|keyboard|navigation|touchscreen|locale|fontScale|layoutDirection\"");
			}
			else
			{
				text.AppendLine("\t\t<activity android:name=\"com.epicgames.unreal.GameActivity\"");
				text.AppendLine("\t\t          android:exported=\"true\"");
				text.AppendLine("\t\t          android:label=\"@string/app_name\"");
				text.AppendLine("\t\t          android:theme=\"@style/UnrealBaseTheme\"");
				text.AppendLine(addDensity ? "\t\t          android:configChanges=\"mcc|mnc|uiMode|density|screenSize|smallestScreenSize|screenLayout|orientation|keyboardHidden|keyboard|navigation|touchscreen|locale|fontScale|layoutDirection\""
											: "\t\t          android:configChanges=\"mcc|mnc|uiMode|screenSize|smallestScreenSize|screenLayout|orientation|keyboardHidden|keyboard|navigation|touchscreen|locale|fontScale|layoutDirection\"");

			}
			if (sdkLevelInt >= 24)
			{
				text.AppendLine("\t\t          android:resizeableActivity=\"{0}\"", allowResizing ? "true" : "false");
			}
			text.AppendLine("\t\t          android:launchMode=\"singleTask\"");
			text.AppendLine(String.Format("\t\t          android:screenOrientation=\"{0}\"", orientation));
			if (extraActivityNodeTags != null)
			{
				foreach (string line in extraActivityNodeTags)
				{
					text.AppendLine("\t\t          " + line);
				}
			}
			text.AppendLine(String.Format("\t\t          android:debuggable=\"{0}\">", isForDistribution ? "false" : "true"));
			text.AppendLine("\t\t\t<meta-data android:name=\"android.app.lib_name\" android:value=\"Unreal\"/>");
			bool needMainIntent = !showLaunchImage && !asisEnabled && !emitPermissionSplash;
			if (needMainIntent || usesZenStreaming)
			{
				text.AppendLine("\t\t\t<intent-filter>");
				if (needMainIntent)
				{
					text.AppendLine("\t\t\t\t<action android:name=\"android.intent.action.MAIN\" />");
					text.AppendLine(String.Format("\t\t\t\t<category android:name=\"android.intent.category.LAUNCHER\" />"));
				}
				if (usesZenStreaming)
				{
					text.AppendLine("\t\t\t\t<action android:name=\"com.epicgames.unreal.Zen.StreamingEnabled\" />");
				}
				text.AppendLine("\t\t\t</intent-filter>");
			}
			if (!String.IsNullOrEmpty(extraActivitySettings))
			{
				extraActivitySettings = extraActivitySettings.Replace("\\n", "\n", StringComparison.Ordinal);
				foreach (string line in extraActivitySettings.Split("\r\n".ToCharArray()))
				{
					text.AppendLine("\t\t\t" + line);
				}
			}
			string activityAdditionsFile = Path.Combine(gameBuildFilesPath, "ManifestActivityAdditions.txt");
			if (File.Exists(activityAdditionsFile))
			{
				foreach (string line in File.ReadAllLines(activityAdditionsFile))
				{
					text.AppendLine("\t\t\t" + line);
				}
			}
			text.AppendLine("\t\t</activity>");

			// For OBB download support
			if (showLaunchImage)
			{
				text.AppendLine("\t\t<activity android:name=\".DownloaderActivity\"");
				text.AppendLine(String.Format("\t\t          android:screenOrientation=\"{0}\"", orientation));
				text.AppendLine(addDensity ? "\t\t          android:configChanges=\"mcc|mnc|uiMode|density|screenSize|orientation|keyboardHidden|keyboard\""
											: "\t\t          android:configChanges=\"mcc|mnc|uiMode|screenSize|orientation|keyboardHidden|keyboard\"");
				text.AppendLine("\t\t          android:theme=\"@style/UnrealSplashTheme\" />");
			}
			else
			{
				text.AppendLine("\t\t<activity android:name=\".DownloaderActivity\" />");
			}

			// Figure out the required startup permissions if targetting devices supporting runtime permissions
			string startupPermissions = "";
			if (targetSDKVersion >= 23 && targetSDKVersion < 30 && !packageForMetaQuest)
			{
				if (configuration != "Shipping" || !useExternalFilesDir)
				{
					startupPermissions = startupPermissions + (startupPermissions.Length > 0 ? "," : "") + "android.permission.WRITE_EXTERNAL_STORAGE";
				}
			}

			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.EngineVersion\" android:value=\"{0}\"/>", engineVersion));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.EngineBranch\" android:value=\"{0}\"/>", _engineBranch));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.ProjectVersion\" android:value=\"{0}\"/>", projectVersion));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.DepthBufferPreference\" android:value=\"{0}\"/>", ConvertDepthBufferIniValue(depthBufferPreference)));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.bPackageDataInsideApk\" android:value=\"{0}\"/>", packageDataInsideApk ? "true" : "false"));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.bVerifyOBBOnStartUp\" android:value=\"{0}\"/>", (isForDistribution && !disableVerifyOBBOnStartUp) ? "true" : "false"));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.bShouldHideUI\" android:value=\"{0}\"/>", enableFullScreen ? "true" : "false"));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.bReacquireAudioFocusOnResume\" android:value=\"{0}\"/>", reacquireAudioFocusOnResume ? "true" : "false"));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.ProjectName\" android:value=\"{0}\"/>", projectName));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.AppType\" android:value=\"{0}\"/>", appType));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.bHasOBBFiles\" android:value=\"{0}\"/>", hasOBBFiles ? "true" : "false"));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.BuildConfiguration\" android:value=\"{0}\"/>", configuration));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.CookedFlavors\" android:value=\"{0}\"/>", cookedFlavors));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.bValidateTextureFormats\" android:value=\"{0}\"/>", validateTextureFormats ? "true" : "false"));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.bUseExternalFilesDir\" android:value=\"{0}\"/>", useExternalFilesDir ? "true" : "false"));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.bPublicLogFiles\" android:value=\"{0}\"/>", publicLogFiles ? "true" : "false"));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.bUseDisplayCutout\" android:value=\"{0}\"/>", useDisplayCutout ? "true" : "false"));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.VirtualKeyboardInputFadeInMs\" android:value=\"{0}\"/>", virtualKeyboardInputFadeInMs));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.RoundedEdgeSafeZone\" android:value=\"{0}\"/>", roundedEdgeSafeZone));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.bAllowIMU\" android:value=\"{0}\"/>", allowIMU ? "true" : "false"));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.bSupportsVulkan\" android:value=\"{0}\"/>", supportsVulkan ? "true" : "false"));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.PropagateAlpha\" android:value=\"{0}\"/>", propagateAlpha));
			text.AppendLine(String.Format("\t\t<meta-data android:name=\"com.epicgames.unreal.GameActivity.StartupPermissions\" android:value=\"{0}\"/>", startupPermissions));
			if (targetSDKVersion >= 29)
			{
				text.AppendLine(String.Format("\t\t<meta-data android:name=\"android.supports_size_changes\" android:value=\"{0}\"/>", supportSizeChanges ? "true" : "false"));
			}
			text.AppendLine("\t\t<meta-data android:name=\"com.google.android.gms.games.APP_ID\"");
			text.AppendLine("\t\t           android:value=\"@string/app_id\" />");
			text.AppendLine("\t\t<meta-data android:name=\"com.google.android.gms.version\"");
			text.AppendLine("\t\t           android:value=\"@integer/google_play_services_version\" />");
			if (supportAdMob)
			{
				text.AppendLine("\t\t<activity android:name=\"com.google.android.gms.ads.AdActivity\"");
				text.AppendLine("\t\t          android:configChanges=\"keyboard|keyboardHidden|orientation|screenLayout|uiMode|screenSize|smallestScreenSize\"/>");
			}
			if (!String.IsNullOrEmpty(extraApplicationSettings))
			{
				extraApplicationSettings = extraApplicationSettings.Replace("\\n", "\n", StringComparison.Ordinal);
				foreach (string line in extraApplicationSettings.Split("\r\n".ToCharArray()))
				{
					text.AppendLine("\t\t" + line);
				}
			}
			string applicationAdditionsFile = Path.Combine(gameBuildFilesPath, "ManifestApplicationAdditions.txt");
			if (File.Exists(applicationAdditionsFile))
			{
				foreach (string line in File.ReadAllLines(applicationAdditionsFile))
				{
					text.AppendLine("\t\t" + line);
				}
			}

			// Declare the 8 OpenGL program compiling services.
			text.AppendLine(@"		<service android:name=""com.epicgames.unreal.psoservices.OGLProgramService"" android:process="":psoprogramservice"" />");
			// Declare the remaining 7 OpenGL program compiling services. (all derived from OGLProgramService)
			for (int i = 1; i < 8; i++)
			{
				string serviceLine = String.Format("		<service android:name=\"com.epicgames.unreal.psoservices.OGLProgramService{0}\" android:process=\":psoprogramservice{0}\" />", i);
				text.AppendLine(serviceLine);
			}

			// Declare the 8 Vulkan program compiling services.
			text.AppendLine(@"		<service android:name=""com.epicgames.unreal.psoservices.VulkanProgramService"" android:process="":psoprogramservice"" />");
			// Declare the remaining 7 Vulkan program compiling services. (all derived from VulkanProgramService)
			for (int i = 1; i < 8; i++)
			{
				string serviceLine = String.Format("		<service android:name=\"com.epicgames.unreal.psoservices.VulkanProgramService{0}\" android:process=\":psoprogramservice{0}\" />", i);
				text.AppendLine(serviceLine);
			}

			// Required for OBB download support
			text.AppendLine("\t\t<service android:name=\"OBBDownloaderService\" />");
			text.AppendLine("\t\t<receiver android:name=\"AlarmReceiver\" android:exported=\"false\"/>");

			text.AppendLine("\t\t<receiver android:name=\"com.epicgames.unreal.LocalNotificationReceiver\" android:exported=\"false\"/>");
			text.AppendLine("\t\t<receiver android:name=\"com.epicgames.unreal.CellularReceiver\" android:exported=\"false\"/>");

			if (restoreNotificationsOnReboot)
			{
				text.AppendLine("\t\t<receiver android:name=\"com.epicgames.unreal.BootCompleteReceiver\" android:exported=\"true\">");
				text.AppendLine("\t\t\t<intent-filter>");
				text.AppendLine("\t\t\t\t<action android:name=\"android.intent.action.BOOT_COMPLETED\" />");
				text.AppendLine("\t\t\t\t<action android:name=\"android.intent.action.QUICKBOOT_POWERON\" />");
				text.AppendLine("\t\t\t\t<action android:name=\"com.htc.intent.action.QUICKBOOT_POWERON\" />");
				text.AppendLine("\t\t\t</intent-filter>");
				text.AppendLine("\t\t</receiver>");
			}

			text.AppendLine("\t\t<receiver android:name=\"com.epicgames.unreal.MulticastBroadcastReceiver\" android:exported=\"true\">");
			text.AppendLine("\t\t\t<intent-filter>");
			text.AppendLine("\t\t\t\t<action android:name=\"com.android.vending.INSTALL_REFERRER\" />");
			text.AppendLine("\t\t\t</intent-filter>");
			text.AppendLine("\t\t</receiver>");

			text.AppendLine(String.Format("\t\t<meta-data android:name=\"android.max_aspect\" android:value=\"{0}\" />", maxAspectRatioString));

			if (targetSDKVersion >= 36)
			{
				// Opt out of Android 16+ restricted resizability so min/maxAspectRatio are honored on large-screen devices.
				// Note: this is ignored on API 37+
				text.AppendLine("\t\t<property android:name=\"android.window.PROPERTY_COMPAT_ALLOW_RESTRICTED_RESIZABILITY\" android:value=\"true\" />");
			}

			text.AppendLine("\t</application>");

			text.AppendLine("");
			text.AppendLine("\t<!-- Requirements -->");

			// check for an override for the requirements section of the manifest
			string requirementsOverrideFile = Path.Combine(gameBuildFilesPath, "ManifestRequirementsOverride.txt");
			if (File.Exists(requirementsOverrideFile))
			{
				foreach (string line in File.ReadAllLines(requirementsOverrideFile))
				{
					text.AppendLine("\t" + line);
				}
			}
			else
			{
				if (packageForMetaQuest)
				{
					// needed for virtual keyboard to work on MetaQuest
					text.AppendLine("\t<uses-feature android:name=\"oculus.software.overlay_keyboard\" android:required=\"false\"/>");

					// need for hand tracking on MetaQuest
					text.AppendLine("\t<uses-feature android:name=\"oculus.software.handtracking\" android:required=\"false\"/>");
					text.AppendLine("\t<uses-permission android:name=\"com.oculus.permission.HAND_TRACKING\"/>");

					// need for passthrough on MetaQuest
					text.AppendLine("\t<uses-feature android:name=\"com.oculus.feature.PASSTHROUGH\" android:required=\"false\" />");
				}

				text.AppendLine("\t<uses-feature android:glEsVersion=\"" + AndroidToolChain.GetGLESVersion(buildForES31) + "\" android:required=\"true\" />");
				text.AppendLine("\t<uses-permission android:name=\"android.permission.INTERNET\"/>");
				text.AppendLine("\t<uses-permission android:name=\"android.permission.ACCESS_NETWORK_STATE\"/>");
				text.AppendLine("\t<uses-permission android:name=\"com.android.vending.CHECK_LICENSE\"/>");
				text.AppendLine("\t<uses-permission android:name=\"android.permission.ACCESS_WIFI_STATE\"/>");

				if (enableMulticastSupport)
				{
					// This permission is needed to be able to acquire a WifiManager.MulticastLock so broadcast/multcast traffic is 
					// not filtered out by the device network interface 
					text.AppendLine("\t<uses-permission android:name=\"android.permission.CHANGE_WIFI_MULTICAST_STATE\"/>");
				}

				if (restoreNotificationsOnReboot)
				{
					text.AppendLine("\t<uses-permission android:name=\"android.permission.RECEIVE_BOOT_COMPLETED\"/>");
				}

				// Apps requesting these permissions are rejected by the Quest App Store
				if (!packageForMetaQuest)
				{
					if (targetSDKVersion >= 23 && targetSDKVersion < 30)
					{
						if (configuration != "Shipping" || !useExternalFilesDir)
						{
							text.AppendLine("\t<uses-permission android:name=\"android.permission.WRITE_EXTERNAL_STORAGE\"/>");
						}
					}
					text.AppendLine("\t<uses-permission android:name=\"android.permission.WAKE_LOCK\"/>");
					//Text.AppendLine("\t<uses-permission android:name=\"android.permission.READ_PHONE_STATE\"/>");
					text.AppendLine("\t<uses-permission android:name=\"android.permission.MODIFY_AUDIO_SETTINGS\"/>");
					text.AppendLine("\t<uses-permission android:name=\"android.permission.VIBRATE\"/>");
				}

				//			Text.AppendLine("\t<uses-permission android:name=\"android.permission.DISABLE_KEYGUARD\"/>");

				if (enableIAP)
				{
					text.AppendLine("\t<uses-permission android:name=\"com.android.vending.BILLING\"/>");
				}
				if (extraPermissions != null)
				{
					foreach (string permission in extraPermissions)
					{
						string trimmedPermission = permission.Trim(' ');
						if (!String.IsNullOrEmpty(trimmedPermission))
						{
							string permissionString = String.Format("\t<uses-permission android:name=\"{0}\"/>", trimmedPermission);
							if (!text.ToString().Contains(permissionString, StringComparison.Ordinal))
							{
								text.AppendLine(permissionString);
							}
						}
					}
				}
				string requirementsAdditionsFile = Path.Combine(gameBuildFilesPath, "ManifestRequirementsAdditions.txt");
				if (File.Exists(requirementsAdditionsFile))
				{
					foreach (string line in File.ReadAllLines(requirementsAdditionsFile))
					{
						text.AppendLine("\t" + line);
					}
				}

				if (!supportingAllTextureFormats)
				{
					text.AppendLine("\t<!-- Supported texture compression formats (cooked) -->");
					if (etc2Enabled && !onlyETC2Enabled)
					{
						text.AppendLine("\t<supports-gl-texture android:name=\"GL_COMPRESSED_RGB8_ETC2\" />");
						text.AppendLine("\t<supports-gl-texture android:name=\"GL_COMPRESSED_RGBA8_ETC2_EAC\" />");
					}
					if (dxtEnabled)
					{
						text.AppendLine("\t<supports-gl-texture android:name=\"GL_EXT_texture_compression_dxt1\" />");
						text.AppendLine("\t<supports-gl-texture android:name=\"GL_EXT_texture_compression_s3tc\" />");
						text.AppendLine("\t<supports-gl-texture android:name=\"GL_NV_texture_compression_s3tc\" />");
					}
					if (astcEnabled)
					{
						text.AppendLine("\t<supports-gl-texture android:name=\"GL_KHR_texture_compression_astc_ldr\" />");
					}
				}
			}

			text.AppendLine("</manifest>");

			// allow plugins to modify final manifest HERE
			XDocument xDoc;
			try
			{
				xDoc = XDocument.Parse(text.ToString());
			}
			catch (Exception e)
			{
				throw new BuildException("AndroidManifest.xml is invalid {0}\n{1}", e, text.ToString());
			}

			_upl!.SetGlobalContextVariable("CompileSDK", sdkLevelInt.ToString());
			_upl!.ProcessPluginNode(arch, "androidManifestUpdates", "", ref xDoc);
			return xDoc.ToString();
		}

		private string GenerateProguard(string arch, string engineSourcePath, string gameBuildFilesPath)
		{
			StringBuilder text = new();

			string proguardFile = Path.Combine(engineSourcePath, "proguard-project.txt");
			if (File.Exists(proguardFile))
			{
				foreach (string line in File.ReadAllLines(proguardFile))
				{
					text.AppendLine(line);
				}
			}

			string proguardAdditionsFile = Path.Combine(gameBuildFilesPath, "ProguardAdditions.txt");
			if (File.Exists(proguardAdditionsFile))
			{
				foreach (string line in File.ReadAllLines(proguardAdditionsFile))
				{
					text.AppendLine(line);
				}
			}

			// add plugin additions
			return _upl!.ProcessPluginNode(arch, "proguardAdditions", text.ToString());
		}

		private void ValidateGooglePlay(string unrealBuildPath)
		{
			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
			bool enableGooglePlaySupport;
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bEnableGooglePlaySupport", out enableGooglePlaySupport);

			if (!enableGooglePlaySupport)
			{
				// do not need to do anything; it is fine
				return;
			}

			string iniAppId;
			bool invalidIniAppId = false;
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "GamesAppID", out iniAppId);

			//validate the value found in the AndroidRuntimeSettings
			if (iniAppId.Length == 0 || !Int64.TryParse(iniAppId, out _))
			{
				invalidIniAppId = true;
			}

			bool invalid = false;
			string replacementId = "";
			string filename = Path.Combine(unrealBuildPath, "res", "values", "GooglePlayAppID.xml");
			if (File.Exists(filename))
			{
				string[] fileContent = File.ReadAllLines(filename);
				int lineIndex = -1;
				foreach (string line in fileContent)
				{
					++lineIndex;

					int startIndex = line.IndexOf("\"app_id\">", StringComparison.Ordinal);
					if (startIndex < 0)
					{
						continue;
					}

					startIndex += 9;
					int endIndex = line.IndexOf("</string>", StringComparison.Ordinal);
					if (endIndex < 0)
					{
						continue;
					}

					string xmlAppId = line.Substring(startIndex, endIndex - startIndex);

					//validate that the AppId matches the .ini value for the GooglePlay AppId, assuming it's valid
					if (!invalidIniAppId && !iniAppId.Equals(xmlAppId, StringComparison.Ordinal))
					{
						Logger.LogInformation("Replacing Google Play AppID in GooglePlayAppID.xml with AndroidRuntimeSettings .ini value");

						invalid = true;
						replacementId = iniAppId;

					}
					else if (xmlAppId.Length == 0 || !Int64.TryParse(xmlAppId, out _))
					{
						Logger.LogWarning("\nWARNING: GooglePlay Games App ID is invalid! Replacing it with \"1\"");

						//write file with something which will fail but not cause an exception if executed
						invalid = true;
						replacementId = "1";
					}

					if (invalid)
					{
						// remove any read only flags if invalid so it can be replaced
						FileInfo destFileInfo = new(filename);
						destFileInfo.Attributes &= ~FileAttributes.ReadOnly;

						//preserve the rest of the file, just fix up this line
						string newLine = line.Replace("\"app_id\">" + xmlAppId + "</string>", "\"app_id\">" + replacementId + "</string>", StringComparison.Ordinal);
						fileContent[lineIndex] = newLine;

						File.WriteAllLines(filename, fileContent);
					}

					break;
				}
			}
			else
			{
				string newAppId;
				// if we don't have an appID to use from the config, write file with something which will fail but not cause an exception if executed
				if (invalidIniAppId)
				{
					Logger.LogWarning("\nWARNING: Creating GooglePlayAppID.xml using a Google Play AppID of \"1\" because there was no valid AppID in AndroidRuntimeSettings!");
					newAppId = "1";
				}
				else
				{
					Logger.LogInformation("Creating GooglePlayAppID.xml with AndroidRuntimeSettings .ini value");
					newAppId = iniAppId;
				}

				File.WriteAllText(filename, XML_HEADER + "\n<resources>\n\t<string name=\"app_id\">" + newAppId + "</string>\n</resources>\n");
			}
		}

		private static bool FilesAreDifferent(string sourceFilename, string destFilename)
		{
			// source must exist
			FileInfo sourceInfo = new(sourceFilename);
			if (!sourceInfo.Exists)
			{
				throw new BuildException("Can't make an APK without file [{0}]", sourceFilename);
			}

			// different if destination doesn't exist
			FileInfo destInfo = new(destFilename);
			if (!destInfo.Exists)
			{
				return true;
			}

			// file lengths differ?
			if (sourceInfo.Length != destInfo.Length)
			{
				return true;
			}

			// validate timestamps
			// Allow 1s slop in case one of the files is on a FAT volume, and the other is not
			if (Math.Abs((sourceInfo.LastWriteTimeUtc - destInfo.LastWriteTimeUtc).TotalSeconds) > 1)
			{
				return true;
			}

			// could check actual bytes just to be sure, but good enough
			return false;
		}

		private static bool FilesAreIdentical(string sourceFilename, string destFilename)
		{
			// source must exist
			FileInfo sourceInfo = new(sourceFilename);
			if (!sourceInfo.Exists)
			{
				throw new BuildException("Can't make an APK without file [{0}]", sourceFilename);
			}

			// different if destination doesn't exist
			FileInfo destInfo = new(destFilename);
			if (!destInfo.Exists)
			{
				return false;
			}

			// file lengths differ?
			if (sourceInfo.Length != destInfo.Length)
			{
				return false;
			}

			using (FileStream sourceStream = new(sourceFilename, FileMode.Open, FileAccess.Read, FileShare.Read))
			using (FileStream destStream = new(destFilename, FileMode.Open, FileAccess.Read, FileShare.Read))
			{
				using (BinaryReader sourceReader = new(sourceStream))
				using (BinaryReader destReader = new(destStream))
				{
					bool eof = false;
					while (!eof)
					{
						byte[] sourceData = sourceReader.ReadBytes(32768);
						if (sourceData.Length == 0)
						{
							eof = true;
							break;
						}

						byte[] destData = destReader.ReadBytes(32768);
						if (!sourceData.SequenceEqual(destData))
						{
							return false;
						}
					}
					return true;
				}
			}
		}

		private bool RequiresOBB(bool disallowPackageInAPK, string obbLocation)
		{
			if (NoObbs)
			{
				Logger.LogInformation("OBBs have been disabled.");
				return false;
			}
			else if (disallowPackageInAPK)
			{
				Logger.LogInformation("APK contains data.");
				return false;
			}
			else if (!String.IsNullOrEmpty(Environment.GetEnvironmentVariable("uebp_LOCAL_ROOT")))
			{
				Logger.LogInformation("On build machine.");
				return true;
			}
			else
			{
				Logger.LogInformation("Looking for OBB.");
				return File.Exists(obbLocation);
			}
		}

		private bool CreateRunGradle(string gradlePath)
		{
			string runGradleBatFilename = Path.Combine(gradlePath, "rungradle.bat");

			// check for an unused drive letter
			string unusedDriveLetter = "";
			bool found = true;
			DriveInfo[] allDrives = DriveInfo.GetDrives();
			for (char driveLetter = 'Z'; driveLetter >= 'A'; driveLetter--)
			{
				unusedDriveLetter = Char.ToString(driveLetter) + ":";
				found = false;
				for (int driveIndex = allDrives.Length - 1; driveIndex >= 0; driveIndex--)
				{
					if (allDrives[driveIndex].Name.StartsWith(unusedDriveLetter, StringComparison.OrdinalIgnoreCase))
					{
						found = true;
						break;
					}
				}
				if (!found)
				{
					break;
				}
			}

			if (found)
			{
				Logger.LogInformation("\nUnable to apply subst, using gradlew.bat directly (all drive letters in use!)");
				return false;
			}

			Logger.LogInformation("\nCreating rungradle.bat to work around commandline length limit (using unused drive letter {UnusedDriveLetter})", unusedDriveLetter);

			// make sure rungradle.bat isn't read-only
			if (File.Exists(runGradleBatFilename))
			{
				FileAttributes attribs = File.GetAttributes(runGradleBatFilename);
				if (attribs.HasFlag(FileAttributes.ReadOnly))
				{
					File.SetAttributes(runGradleBatFilename, attribs & ~FileAttributes.ReadOnly);
				}
			}

			// The letter that was free now may be taken by another build before (or between, e.g. across Gradle retries)
			// runs of this script. subst fails on a taken letter, so the script claims one at run time, preferring the one
			// found above; otherwise it could pushd into another build's mapping and later subst /d it out from under them.
			string candidateDriveLetters = unusedDriveLetter.Substring(0, 1);
			for (char driveLetter = 'Z'; driveLetter >= 'A'; driveLetter--)
			{
				if (driveLetter != unusedDriveLetter[0])
				{
					candidateDriveLetters += " " + driveLetter;
				}
			}

			string runGradleBatText =
					"@echo off\n" +
					"setlocal\n" +
					"set GRADLEPATH=%~dp0\n" +
					"set GRADLE_CMD_LINE_ARGS=\n" +
					":setupArgs\n" +
					"if \"\"%1\"\"==\"\"\"\" goto doneStart\n" +
					"set GRADLE_CMD_LINE_ARGS=%GRADLE_CMD_LINE_ARGS% %1\n" +
					"shift\n" +
					"goto setupArgs\n\n" +
					":doneStart\n" +
					"set GRADLEDRIVE=\n" +
					"for %%D in (" + candidateDriveLetters + ") do if not defined GRADLEDRIVE (subst %%D: \"%CD%\" >nul 2>&1 && set \"GRADLEDRIVE=%%D:\")\n" +
					"if not defined GRADLEDRIVE goto noSubst\n" +
					"pushd %GRADLEDRIVE%\n" +
					"call \"%GRADLEPATH%\\gradlew.bat\" %GRADLE_CMD_LINE_ARGS%\n" +
					"set GRADLEERROR=%ERRORLEVEL%\n" +
					"popd\n" +
					"subst %GRADLEDRIVE% /d\n" +
					"exit /b %GRADLEERROR%\n\n" +
					":noSubst\n" +
					"echo No free drive letter for subst, running gradlew.bat directly\n" +
					"call \"%GRADLEPATH%\\gradlew.bat\" %GRADLE_CMD_LINE_ARGS%\n" +
					"exit /b %ERRORLEVEL%\n";

			File.WriteAllText(runGradleBatFilename, runGradleBatText);

			return true;
		}

		private bool BundleEnabled()
		{
			if (FastIterate || ForceAPKGeneration)
			{
				return false;
			}
			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bEnableBundle", out bool enableBundle);
			return enableBundle;
		}

		private bool IsLicenseAgreementValid()
		{
			string licensePath = Environment.ExpandEnvironmentVariables("%ANDROID_HOME%/licenses");

			// directory must exist
			if (!Directory.Exists(licensePath))
			{
				Logger.LogInformation("Directory doesn't exist {LicensePath}", licensePath);
				return false;
			}

			// license file must exist
			string licenseFilename = Path.Combine(licensePath, "android-sdk-license");
			if (!File.Exists(licenseFilename))
			{
				Logger.LogInformation("File doesn't exist {LicenseFilename}", licenseFilename);
				return false;
			}

			// ignore contents of hash for now (Gradle will report if it isn't valid)
			return true;
		}

		private void GetMinTargetSDKVersions(AndroidToolChain toolChain, UnrealPluginLanguage upl, string ndkArch, bool enableBundle, out int minSDKVersion, out int targetSDKVersion, out int ndkLevelInt)
		{
			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);
			ini.GetInt32("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "MinSDKVersion", out minSDKVersion);
			ini.GetInt32("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "TargetSDKVersion", out targetSDKVersion);

			// Check for targetSDKOverride from UPL
			string targetOverride = upl.ProcessPluginNode(ndkArch, "targetSDKOverride", "");
			if (!String.IsNullOrEmpty(targetOverride))
			{
				if (Int32.TryParse(targetOverride, out int overrideInt))
				{
					targetSDKVersion = overrideInt;
				}
			}

			if ((toolChain.BuildWithSanitizer() != AndroidToolChain.ClangSanitizer.None) && (minSDKVersion < 27))
			{
				minSDKVersion = 27;
				Logger.LogInformation("Fixing minSdkVersion; requires minSdkVersion of {MinVer} for Clang's Sanitizers", minSDKVersion);
			}

			if (enableBundle && minSDKVersion < _minimumSDKLevelForBundle)
			{
				minSDKVersion = _minimumSDKLevelForBundle;
				Logger.LogInformation("Fixing minSdkVersion; requires minSdkVersion of {MinVer} for App Bundle support", _minimumSDKLevelForBundle);
			}

			// Make sure minSdkVersion is at least 13 (need this for appcompat-v13 used by AndroidPermissions)
			// this may be changed by active plugins (Google Play Services 11.0.4 needs 14 for example)
			if (minSDKVersion < _minimumSDKLevelForGradle)
			{
				minSDKVersion = _minimumSDKLevelForGradle;
				Logger.LogInformation("Fixing minSdkVersion; requires minSdkVersion of {MinVer} with Gradle based on active plugins", _minimumSDKLevelForGradle);
			}

			// Get NDK API level and enforce minimum
			ndkLevelInt = toolChain.GetNdkApiLevelInt();
			if (ndkLevelInt < AndroidToolChain.MinimumNDKAPILevel)
			{
				// 21 is required for GL ES3.1, 26 for ANativeWindow_setBuffersTransform
				ndkLevelInt = AndroidToolChain.MinimumNDKAPILevel;
			}

			// fix up the MinSdkVersion to be at least NDKLevelInt
			if (minSDKVersion < ndkLevelInt)
			{
				Logger.LogInformation("Fixing minSdkVersion; NDK level is {NDKLevelInt} which is above minSdkVersion {MinSDKVersion}.", ndkLevelInt, minSDKVersion);
				minSDKVersion = ndkLevelInt;
			}

			// fix up the TargetSDK to be at least MinSdkVersion
			if (targetSDKVersion < minSDKVersion)
			{
				Logger.LogInformation("Fixing targetSdkVersion; minSdkVersion is {MinSDKVersion} which is above targetSdkVersion {TargetSDKVersion}.", minSDKVersion, targetSDKVersion);
				targetSDKVersion = minSDKVersion;
			}
		}

		private static readonly uint[] s_crcTablesSB8 = [
			0x00000000, 0x77073096, 0xee0e612c, 0x990951ba, 0x076dc419, 0x706af48f, 0xe963a535, 0x9e6495a3, 0x0edb8832, 0x79dcb8a4, 0xe0d5e91e, 0x97d2d988, 0x09b64c2b, 0x7eb17cbd, 0xe7b82d07, 0x90bf1d91,
			0x1db71064, 0x6ab020f2, 0xf3b97148, 0x84be41de, 0x1adad47d, 0x6ddde4eb, 0xf4d4b551, 0x83d385c7, 0x136c9856, 0x646ba8c0, 0xfd62f97a, 0x8a65c9ec, 0x14015c4f, 0x63066cd9, 0xfa0f3d63, 0x8d080df5,
			0x3b6e20c8, 0x4c69105e, 0xd56041e4, 0xa2677172, 0x3c03e4d1, 0x4b04d447, 0xd20d85fd, 0xa50ab56b, 0x35b5a8fa, 0x42b2986c, 0xdbbbc9d6, 0xacbcf940, 0x32d86ce3, 0x45df5c75, 0xdcd60dcf, 0xabd13d59,
			0x26d930ac, 0x51de003a, 0xc8d75180, 0xbfd06116, 0x21b4f4b5, 0x56b3c423, 0xcfba9599, 0xb8bda50f, 0x2802b89e, 0x5f058808, 0xc60cd9b2, 0xb10be924, 0x2f6f7c87, 0x58684c11, 0xc1611dab, 0xb6662d3d,
			0x76dc4190, 0x01db7106, 0x98d220bc, 0xefd5102a, 0x71b18589, 0x06b6b51f, 0x9fbfe4a5, 0xe8b8d433, 0x7807c9a2, 0x0f00f934, 0x9609a88e, 0xe10e9818, 0x7f6a0dbb, 0x086d3d2d, 0x91646c97, 0xe6635c01,
			0x6b6b51f4, 0x1c6c6162, 0x856530d8, 0xf262004e, 0x6c0695ed, 0x1b01a57b, 0x8208f4c1, 0xf50fc457, 0x65b0d9c6, 0x12b7e950, 0x8bbeb8ea, 0xfcb9887c, 0x62dd1ddf, 0x15da2d49, 0x8cd37cf3, 0xfbd44c65,
			0x4db26158, 0x3ab551ce, 0xa3bc0074, 0xd4bb30e2, 0x4adfa541, 0x3dd895d7, 0xa4d1c46d, 0xd3d6f4fb, 0x4369e96a, 0x346ed9fc, 0xad678846, 0xda60b8d0, 0x44042d73, 0x33031de5, 0xaa0a4c5f, 0xdd0d7cc9,
			0x5005713c, 0x270241aa, 0xbe0b1010, 0xc90c2086, 0x5768b525, 0x206f85b3, 0xb966d409, 0xce61e49f, 0x5edef90e, 0x29d9c998, 0xb0d09822, 0xc7d7a8b4, 0x59b33d17, 0x2eb40d81, 0xb7bd5c3b, 0xc0ba6cad,
			0xedb88320, 0x9abfb3b6, 0x03b6e20c, 0x74b1d29a, 0xead54739, 0x9dd277af, 0x04db2615, 0x73dc1683, 0xe3630b12, 0x94643b84, 0x0d6d6a3e, 0x7a6a5aa8, 0xe40ecf0b, 0x9309ff9d, 0x0a00ae27, 0x7d079eb1,
			0xf00f9344, 0x8708a3d2, 0x1e01f268, 0x6906c2fe, 0xf762575d, 0x806567cb, 0x196c3671, 0x6e6b06e7, 0xfed41b76, 0x89d32be0, 0x10da7a5a, 0x67dd4acc, 0xf9b9df6f, 0x8ebeeff9, 0x17b7be43, 0x60b08ed5,
			0xd6d6a3e8, 0xa1d1937e, 0x38d8c2c4, 0x4fdff252, 0xd1bb67f1, 0xa6bc5767, 0x3fb506dd, 0x48b2364b, 0xd80d2bda, 0xaf0a1b4c, 0x36034af6, 0x41047a60, 0xdf60efc3, 0xa867df55, 0x316e8eef, 0x4669be79,
			0xcb61b38c, 0xbc66831a, 0x256fd2a0, 0x5268e236, 0xcc0c7795, 0xbb0b4703, 0x220216b9, 0x5505262f, 0xc5ba3bbe, 0xb2bd0b28, 0x2bb45a92, 0x5cb36a04, 0xc2d7ffa7, 0xb5d0cf31, 0x2cd99e8b, 0x5bdeae1d,
			0x9b64c2b0, 0xec63f226, 0x756aa39c, 0x026d930a, 0x9c0906a9, 0xeb0e363f, 0x72076785, 0x05005713, 0x95bf4a82, 0xe2b87a14, 0x7bb12bae, 0x0cb61b38, 0x92d28e9b, 0xe5d5be0d, 0x7cdcefb7, 0x0bdbdf21,
			0x86d3d2d4, 0xf1d4e242, 0x68ddb3f8, 0x1fda836e, 0x81be16cd, 0xf6b9265b, 0x6fb077e1, 0x18b74777, 0x88085ae6, 0xff0f6a70, 0x66063bca, 0x11010b5c, 0x8f659eff, 0xf862ae69, 0x616bffd3, 0x166ccf45,
			0xa00ae278, 0xd70dd2ee, 0x4e048354, 0x3903b3c2, 0xa7672661, 0xd06016f7, 0x4969474d, 0x3e6e77db, 0xaed16a4a, 0xd9d65adc, 0x40df0b66, 0x37d83bf0, 0xa9bcae53, 0xdebb9ec5, 0x47b2cf7f, 0x30b5ffe9,
			0xbdbdf21c, 0xcabac28a, 0x53b39330, 0x24b4a3a6, 0xbad03605, 0xcdd70693, 0x54de5729, 0x23d967bf, 0xb3667a2e, 0xc4614ab8, 0x5d681b02, 0x2a6f2b94, 0xb40bbe37, 0xc30c8ea1, 0x5a05df1b, 0x2d02ef8d
		];

		/// <summary>
		/// Replaces a SO in an existing apk, performing an alignment.
		/// This function can throw IO exceptions, ensure usage of proper try/catch handling
		/// </summary>
		/// <param name="sourceApk">The base apk to align</param>
		/// <param name="targetApk">Path to output the newly aligned apk</param>
		/// <param name="logger">Logger</param>
		/// <param name="sourceSOFile">SO file to use as a replacement</param>
		/// <param name="relativeSOFile">Path of the SO file to replace, relative to the apk</param>
		public static void CopyAPKAndReplaceSO(FileReference sourceApk, FileReference targetApk, FileReference sourceSOFile, string relativeSOFile, ILogger logger)
		{
			string directoryFilename = targetApk.FullName + ".dir";

			using BinaryReader sourceReader = new(new FileStream(sourceApk.FullName, FileMode.Open, FileAccess.Read));
			using BinaryWriter destWriter = new(new FileStream(targetApk.FullName, FileMode.Create));
			using BinaryWriter directoryWriter = new(new FileStream(directoryFilename, FileMode.Create));
			{
				byte[] copyBuffer = new byte[65536];
				ushort totalEntries = 0;
				uint remaining;

				uint signature = 0x02014b50;
				ushort dirVersion = 0;
				ushort diskNumber = 0;
				ushort diskStart = 0;
				ushort internalAttr = 0;
				uint externalAttr = 0;
				ushort commentLen = 0;

				// copy files
				while (true)
				{
					uint header = sourceReader.ReadUInt32();
					if (header != 0x04034b50)
					{
						sourceReader.Close();
						break;
					}

					ushort version = sourceReader.ReadUInt16();
					ushort flags = sourceReader.ReadUInt16();
					ushort compression = sourceReader.ReadUInt16();
					ushort modTime = sourceReader.ReadUInt16();
					ushort modDate = sourceReader.ReadUInt16();
					uint crc32Value = sourceReader.ReadUInt32();
					uint compressedSize = sourceReader.ReadUInt32();
					uint uncompressedSize = sourceReader.ReadUInt32();
					ushort filenameLen = sourceReader.ReadUInt16();
					ushort extraLen = sourceReader.ReadUInt16();
					byte[] filename = new byte[filenameLen];
					sourceReader.BaseStream.ReadExactly(filename, 0, filenameLen);
					byte[] extra = new byte[extraLen];
					sourceReader.BaseStream.ReadExactly(extra, 0, extraLen);

					string filenameStr = Encoding.UTF8.GetString(filename, 0, filenameLen);
					if (!filenameStr.Equals(relativeSOFile, StringComparison.OrdinalIgnoreCase))
					{
						totalEntries++;
						uint location = (uint)destWriter.BaseStream.Position;

						// calculate location after header and any additional alignment needed (only if uncompressed)
						uint headerSize = (uint)(4 + 2 + 2 + 2 + 2 + 2 + 4 + 4 + 4 + 2 + 2 + filenameLen + extraLen);
						uint headerEnd = location + headerSize;
						uint dataStart = (uint)((headerEnd + 3) & ~3);
						ushort extraAlign = (ushort)(compression != 0 ? 0 : (dataStart - headerEnd));

						// write local header
						destWriter.Write(header);
						destWriter.Write(version);
						destWriter.Write(flags);
						destWriter.Write(compression);
						destWriter.Write(modTime);
						destWriter.Write(modDate);
						destWriter.Write(crc32Value);
						destWriter.Write(compressedSize);
						destWriter.Write(uncompressedSize);
						destWriter.Write(filenameLen);
						destWriter.Write((ushort)(extraLen + extraAlign));
						destWriter.BaseStream.Write(filename, 0, filenameLen);
						destWriter.BaseStream.Write(extra, 0, extraLen);
						while (extraAlign-- > 0)
						{
							destWriter.Write((byte)0);
						}

						// copy file data as-is
						remaining = compressedSize;
						while (remaining > 0)
						{
							int copySize = remaining < 65536 ? (int)remaining : 65536;
							int bytesRead = sourceReader.BaseStream.Read(copyBuffer, 0, copySize);
							destWriter.BaseStream.Write(copyBuffer, 0, bytesRead);
							remaining -= (uint)bytesRead;
						}

						// write central directory entry for this file
						directoryWriter.Write(signature);
						directoryWriter.Write(dirVersion);
						directoryWriter.Write(version);
						directoryWriter.Write(flags);
						directoryWriter.Write(compression);
						directoryWriter.Write(modTime);
						directoryWriter.Write(modDate);
						directoryWriter.Write(crc32Value);
						directoryWriter.Write(compressedSize);
						directoryWriter.Write(uncompressedSize);
						directoryWriter.Write(filenameLen);
						directoryWriter.Write(extraLen);
						directoryWriter.Write(commentLen);
						directoryWriter.Write(diskStart);
						directoryWriter.Write(internalAttr);
						directoryWriter.Write(externalAttr);
						directoryWriter.Write(location);
						directoryWriter.BaseStream.Write(filename, 0, filenameLen);
						directoryWriter.BaseStream.Write(extra, 0, extraLen);
						// write comment here if there was one
					}
					else
					{
						// replace with the new .SO
						try
						{
							FileStream sourceFile = File.OpenRead(sourceSOFile.FullName);
							uint sourceCompressedSize = compressedSize;
							uncompressedSize = (uint)sourceFile.Length;
							compressedSize = 0;
							compression = 8;        // deflate

							// calculate CRC32
							crc32Value = 0x0;
							crc32Value = ~crc32Value;
							remaining = uncompressedSize;
							while (remaining > 0)
							{
								int copySize = remaining < 65536 ? (int)remaining : 65536;
								int bytesRead = sourceFile.Read(copyBuffer, 0, copySize);
								remaining -= (uint)bytesRead;
								for (uint index = 0; index < bytesRead; index++)
								{
									crc32Value = (crc32Value >> 8) ^ s_crcTablesSB8[(crc32Value ^ (uint)copyBuffer[index]) & 0xff];
								}
							}
							crc32Value = ~crc32Value;
							sourceFile.Position = 0;

							totalEntries++;
							uint location = (uint)destWriter.BaseStream.Position;

							using (MemoryStream compressedStream = new())
							{
								using (DeflateStream compressor = new(compressedStream, CompressionMode.Compress, leaveOpen: true))
								{
									sourceFile.CopyTo(compressor);
									sourceFile.Close();
								}

								byte[] compressedBuffer = compressedStream.GetBuffer();
								compressedSize = (uint)compressedStream.Length;

								// write local header
								destWriter.Write(header);
								destWriter.Write(version);
								destWriter.Write(flags);
								destWriter.Write(compression);
								destWriter.Write(modTime);
								destWriter.Write(modDate);
								destWriter.Write(crc32Value);
								destWriter.Write(compressedSize);
								destWriter.Write(uncompressedSize);
								destWriter.Write(filenameLen);
								destWriter.Write(extraLen);
								destWriter.BaseStream.Write(filename, 0, filenameLen);
								destWriter.BaseStream.Write(extra, 0, extraLen);

								// write compressed data
								destWriter.BaseStream.Write(compressedBuffer, 0, (int)compressedSize);

								// advance the base stream forward by the source file size so we land on the next header
								sourceReader.BaseStream.Position += sourceCompressedSize;
							}

							// write central directory entry for this file
							directoryWriter.Write(signature);
							directoryWriter.Write(dirVersion);
							directoryWriter.Write(version);
							directoryWriter.Write(flags);
							directoryWriter.Write(compression);
							directoryWriter.Write(modTime);
							directoryWriter.Write(modDate);
							directoryWriter.Write(crc32Value);
							directoryWriter.Write(compressedSize);
							directoryWriter.Write(uncompressedSize);
							directoryWriter.Write(filenameLen);
							directoryWriter.Write(extraLen);
							directoryWriter.Write(commentLen);
							directoryWriter.Write(diskStart);
							directoryWriter.Write(internalAttr);
							directoryWriter.Write(externalAttr);
							directoryWriter.Write(location);
							directoryWriter.BaseStream.Write(filename, 0, filenameLen);
							directoryWriter.BaseStream.Write(extra, 0, extraLen);
							// write comment here if there was one
						}
						catch (IOException e)
						{
							logger.LogInformation("Failed to add {SourceSOFile} to APK: Reason = {Reason}", sourceSOFile, e.ToString());
							directoryWriter.Close();
							File.Delete(directoryFilename);
							destWriter.Close();
							FileReference.Delete(targetApk);
							throw;
						}
					}
				}

				uint centralDirectoryLocation = (uint)destWriter.BaseStream.Position;

				// copy the directory to the end of the APK
				uint directorySize = (uint)directoryWriter.BaseStream.Position;
				directoryWriter.BaseStream.Position = 0;
				remaining = directorySize;
				while (remaining > 0)
				{
					int copySize = remaining < 65536 ? (int)remaining : 65536;
					int bytesRead = directoryWriter.BaseStream.Read(copyBuffer, 0, copySize);
					destWriter.BaseStream.Write(copyBuffer, 0, bytesRead);
					remaining -= (uint)bytesRead;
				}
				directoryWriter.Close();
				File.Delete(directoryFilename);

				// write end of central directory record
				signature = 0x06054b50;
				destWriter.Write(signature);
				destWriter.Write(diskNumber);
				destWriter.Write(diskStart);
				destWriter.Write(totalEntries);
				destWriter.Write(totalEntries);
				destWriter.Write(directorySize);
				destWriter.Write(centralDirectoryLocation);
				destWriter.Write(commentLen);
				destWriter.Close();
			}
		}

		private void CreateGradlePropertiesFiles(AndroidToolChain toolChain, int minSDKVersion, int targetSDKVersion, string compileSDKVersion, string buildToolsVersion, string packageName,
			string? destApkName, string ndkArch, string unrealBuildFilesPath, string gameBuildFilesPath, string unrealBuildGradleAppPath, string unrealBuildPath, string unrealBuildGradlePath,
			bool forDistribution, bool isEmbedded, List<string> obbFiles, bool javaPerfettoMarkers)
		{
			// Create gradle.properties
			StringBuilder gradleProperties = new();

			int storeVersion = GetStoreVersion(GetUnrealArch(ndkArch));
			string versionDisplayName = GetVersionDisplayName(isEmbedded);

			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);

			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bEnableUniversalAPK", out bool enableUniversalAPK);

			gradleProperties.AppendLine("org.gradle.daemon=false");
			gradleProperties.AppendLine("org.gradle.jvmargs=-XX:MaxHeapSize=4096m -Xmx9216m");
			gradleProperties.AppendLine("systemProp.org.gradle.internal.http.connectionTimeout=15000");
			gradleProperties.AppendLine("systemProp.org.gradle.internal.http.socketTimeout=30000");
			// Gradle's default per-request dependency download retry gives up after ~3s (3 attempts, 1s doubling backoff);
			// widen it to 5 attempts at 10/20/40/80s to ride out a minutes-long repository outage (e.g. HTTP 503 on an AAR).
			gradleProperties.AppendLine("systemProp.org.gradle.internal.network.retry.max.attempts=5");
			gradleProperties.AppendLine("systemProp.org.gradle.internal.network.retry.initial.backOff=10000");
			gradleProperties.AppendLine("android.injected.testOnly=false");
			gradleProperties.AppendLine("android.useAndroidX=true");
			gradleProperties.AppendLine("android.enableJetifier=true");
			gradleProperties.AppendLine(String.Format("COMPILE_SDK_VERSION={0}", compileSDKVersion));
			gradleProperties.AppendLine(String.Format("BUILD_TOOLS_VERSION={0}", buildToolsVersion));
			gradleProperties.AppendLine(String.Format("PACKAGE_NAME={0}", packageName));
			gradleProperties.AppendLine(String.Format("MIN_SDK_VERSION={0}", minSDKVersion.ToString()));
			gradleProperties.AppendLine(String.Format("TARGET_SDK_VERSION={0}", targetSDKVersion.ToString()));
			gradleProperties.AppendLine(String.Format("STORE_VERSION={0}", storeVersion.ToString()));
			gradleProperties.AppendLine(String.Format("VERSION_DISPLAY_NAME={0}", versionDisplayName));

			string ndkPath = Environment.GetEnvironmentVariable("NDKROOT")!.Replace("\\", "/", StringComparison.Ordinal);
			int ndkVersionIndex = ndkPath.LastIndexOf('/');
			string ndkVersion = ndkVersionIndex > 0 ? ndkPath.Substring(ndkVersionIndex + 1) : DEFAULT_NDK_VERSION;
			gradleProperties.AppendLine(String.Format("NDK_VERSION={0}", ndkVersion));
			gradleProperties.AppendLine(String.Format("NDK_PATH={0}", ndkPath));

			if (destApkName != null)
			{
				gradleProperties.AppendLine(String.Format("OUTPUT_PATH={0}", Path.GetDirectoryName(destApkName)!.Replace("\\", "/", StringComparison.Ordinal)));
				gradleProperties.AppendLine(String.Format("OUTPUT_FILENAME={0}", Path.GetFileName(destApkName)));

				string bundleFilename = Path.GetFileName(destApkName).Replace(".apk", ".aab", StringComparison.Ordinal);
				gradleProperties.AppendLine(String.Format("OUTPUT_BUNDLEFILENAME={0}", bundleFilename));

				if (enableUniversalAPK)
				{
					string universalAPKFilename = Path.GetFileName(destApkName).Replace(".apk", "_universal.apk", StringComparison.Ordinal);
					gradleProperties.AppendLine("OUTPUT_UNIVERSALFILENAME=" + universalAPKFilename);
				}
			}

			int obbFileIndex = 0;
			gradleProperties.AppendLine(String.Format("OBB_FILECOUNT={0}", obbFiles.Count));
			foreach (string obbFile in obbFiles)
			{
				gradleProperties.AppendLine(String.Format("OBB_FILE{0}={1}", obbFileIndex++, obbFile.Replace("\\", "/", StringComparison.Ordinal)));
			}

			gradleProperties.AppendLine("ANDROID_TOOLS_BUILD_GRADLE_VERSION={0}", ANDROID_TOOLS_BUILD_GRADLE_VERSION);
			gradleProperties.AppendLine("BUNDLETOOL_JAR=" + Path.GetFullPath(Path.Combine(unrealBuildFilesPath, "..", "Prebuilt", "bundletool", BUNDLETOOL_JAR)).Replace("\\", "/", StringComparison.Ordinal));
			gradleProperties.AppendLine("GENUNIVERSALAPK_JAR=" + Path.GetFullPath(Path.Combine(unrealBuildFilesPath, "..", "Prebuilt", "GenUniversalAPK", "bin", "GenUniversalAPK.jar")).Replace("\\", "/", StringComparison.Ordinal));

			// add any Gradle properties from UPL
			string gradlePropertiesUPL = _upl!.ProcessPluginNode(ndkArch, "gradleProperties", "");
			gradleProperties.AppendLine(gradlePropertiesUPL);

			// Create abi.gradle
			StringBuilder abiGradle = new();
			abiGradle.AppendLine("android {");
			abiGradle.AppendLine("\tdefaultConfig {");
			abiGradle.AppendLine("\t\tndk {");
			abiGradle.AppendLine(String.Format("\t\t\tabiFilter \"{0}\"", ndkArch));
			abiGradle.AppendLine("\t\t}");
			abiGradle.AppendLine("\t}");
			abiGradle.AppendLine("}");
			string abiGradleFilename = Path.Combine(unrealBuildGradleAppPath, "abi.gradle");
			File.WriteAllText(abiGradleFilename, abiGradle.ToString());

			StringBuilder gradleBuildAdditionsContent = new();
			gradleBuildAdditionsContent.AppendLine("apply from: 'aar-imports.gradle'");
			gradleBuildAdditionsContent.AppendLine("apply from: 'projects.gradle'");
			gradleBuildAdditionsContent.AppendLine("apply from: 'abi.gradle'");

			bool enableBundle, bundleABISplit, bundleLanguageSplit, bundleDensitySplit;
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bEnableBundle", out enableBundle);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bBundleABISplit", out bundleABISplit);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bBundleLanguageSplit", out bundleLanguageSplit);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bBundleDensitySplit", out bundleDensitySplit);

			gradleBuildAdditionsContent.AppendLine("android {");

			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bExtractNativeLibs", out bool extractNativeLibs);
			AndroidToolChain.ClangSanitizer sanitizer = toolChain.BuildWithSanitizer();
			// hwasan on NDK r26b+ requires wrap.sh that needs to be unpacked
			if ((sanitizer != AndroidToolChain.ClangSanitizer.None && (sanitizer != AndroidToolChain.ClangSanitizer.HwAddress || AndroidToolChain.HasEmbeddedHWASanSupport())) || EnableScudoMemoryTracing)
			{
				extractNativeLibs = true;
			}
			if (extractNativeLibs)
			{
				gradleBuildAdditionsContent.AppendLine("\tpackagingOptions {");
				gradleBuildAdditionsContent.AppendLine("\t\tjniLibs {");
				gradleBuildAdditionsContent.AppendLine("\t\t\tuseLegacyPackaging=true");
				gradleBuildAdditionsContent.AppendLine("\t\t}");
				gradleBuildAdditionsContent.AppendLine("\t}");
			}

			if (!ForceAPKGeneration && enableBundle)
			{
				gradleBuildAdditionsContent.AppendLine("\tbundle {");
				gradleBuildAdditionsContent.AppendLine("\t\tabi { enableSplit = " + (bundleABISplit ? "true" : "false") + " }");
				gradleBuildAdditionsContent.AppendLine("\t\tlanguage { enableSplit = " + (bundleLanguageSplit ? "true" : "false") + " }");
				gradleBuildAdditionsContent.AppendLine("\t\tdensity { enableSplit = " + (bundleDensitySplit ? "true" : "false") + " }");
				gradleBuildAdditionsContent.AppendLine("\t}");
			}

			string debugKeyAlias, debugKeyStore, debugKeyStorePassword, debugKeyPassword;
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "DebugKeyStore", out debugKeyStore);
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "DebugKeyAlias", out debugKeyAlias);
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "DebugKeyStorePassword", out debugKeyStorePassword);
			ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "DebugKeyPassword", out debugKeyPassword);

			bool hasCustomDebugKeystore = false;
			if (!String.IsNullOrEmpty(debugKeyStore) && !String.IsNullOrEmpty(debugKeyAlias) && !String.IsNullOrEmpty(debugKeyStorePassword))
			{
				if (String.IsNullOrEmpty(debugKeyPassword) || debugKeyPassword == "_sameaskeystore_")
				{
					debugKeyPassword = debugKeyStorePassword;
				}

				string debugKeyStoreFilename = Path.Combine(unrealBuildPath, debugKeyStore);
				if (!File.Exists(debugKeyStoreFilename))
				{
					Logger?.LogWarning("Debug keystore file is missing. Check the DistributionSettings section in the Android tab of Project Settings");
				}
				else
				{
					hasCustomDebugKeystore = true;

					gradleProperties.AppendLine(String.Format("DEBUG_STORE_FILE={0}", debugKeyStoreFilename.Replace("\\", "/", StringComparison.Ordinal)));
					gradleProperties.AppendLine(String.Format("DEBUG_STORE_PASSWORD={0}", debugKeyStorePassword));
					gradleProperties.AppendLine(String.Format("DEBUG_KEY_ALIAS={0}", debugKeyAlias));
					gradleProperties.AppendLine(String.Format("DEBUG_KEY_PASSWORD={0}", debugKeyPassword));

					gradleBuildAdditionsContent.AppendLine("\tsigningConfigs {");
					gradleBuildAdditionsContent.AppendLine("\t\tdebug {");
					gradleBuildAdditionsContent.AppendLine(String.Format("\t\t\tstoreFile file('{0}')", debugKeyStoreFilename.Replace("\\", "/", StringComparison.Ordinal)));
					gradleBuildAdditionsContent.AppendLine(String.Format("\t\t\tstorePassword '{0}'", debugKeyStorePassword));
					gradleBuildAdditionsContent.AppendLine(String.Format("\t\t\tkeyAlias '{0}'", debugKeyAlias));
					gradleBuildAdditionsContent.AppendLine(String.Format("\t\t\tkeyPassword '{0}'", debugKeyPassword));
					gradleBuildAdditionsContent.AppendLine("\t\t}");
					gradleBuildAdditionsContent.AppendLine("\t}");
				}
			}

			if (forDistribution)
			{
				string keyAlias, keyStore, keyStorePassword, keyPassword;
				ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "KeyStore", out keyStore);
				ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "KeyAlias", out keyAlias);
				ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "KeyStorePassword", out keyStorePassword);
				ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "KeyPassword", out keyPassword);

				if (String.IsNullOrEmpty(keyStore) || String.IsNullOrEmpty(keyAlias) || String.IsNullOrEmpty(keyStorePassword))
				{
					throw new BuildException("DistributionSigning settings are not all set. Check the DistributionSettings section in the Android tab of Project Settings");
				}

				if (String.IsNullOrEmpty(keyPassword) || keyPassword == "_sameaskeystore_")
				{
					keyPassword = keyStorePassword;
				}

				// Make sure the keystore file exists
				string keyStoreFilename = Path.Combine(unrealBuildPath, keyStore);
				if (!File.Exists(keyStoreFilename))
				{
					throw new BuildException("Keystore file is missing. Check the DistributionSettings section in the Android tab of Project Settings");
				}

				gradleProperties.AppendLine(String.Format("STORE_FILE={0}", keyStoreFilename.Replace("\\", "/", StringComparison.Ordinal)));
				gradleProperties.AppendLine(String.Format("STORE_PASSWORD={0}", keyStorePassword));
				gradleProperties.AppendLine(String.Format("KEY_ALIAS={0}", keyAlias));
				gradleProperties.AppendLine(String.Format("KEY_PASSWORD={0}", keyPassword));

				gradleBuildAdditionsContent.AppendLine("\tsigningConfigs {");
				gradleBuildAdditionsContent.AppendLine("\t\trelease {");
				gradleBuildAdditionsContent.AppendLine(String.Format("\t\t\tstoreFile file('{0}')", keyStoreFilename.Replace("\\", "/", StringComparison.Ordinal)));
				gradleBuildAdditionsContent.AppendLine(String.Format("\t\t\tstorePassword '{0}'", keyStorePassword));
				gradleBuildAdditionsContent.AppendLine(String.Format("\t\t\tkeyAlias '{0}'", keyAlias));
				gradleBuildAdditionsContent.AppendLine(String.Format("\t\t\tkeyPassword '{0}'", keyPassword));
				gradleBuildAdditionsContent.AppendLine("\t\t}");
				gradleBuildAdditionsContent.AppendLine("\t}");

				// Generate the Proguard file contents and write it
				string proguardContents = GenerateProguard(ndkArch, unrealBuildFilesPath, gameBuildFilesPath);
				string proguardFilename = Path.Combine(unrealBuildGradleAppPath, "proguard-rules.pro");
				SafeDeleteFile(proguardFilename);
				File.WriteAllText(proguardFilename, proguardContents);
			}
			else
			{
				// empty just for Gradle not to complain
				gradleProperties.AppendLine("STORE_FILE=");
				gradleProperties.AppendLine("STORE_PASSWORD=");
				gradleProperties.AppendLine("KEY_ALIAS=");
				gradleProperties.AppendLine("KEY_PASSWORD=");

				// empty just for Gradle not to complain
				gradleBuildAdditionsContent.AppendLine("\tsigningConfigs {");
				gradleBuildAdditionsContent.AppendLine("\t\trelease {");
				gradleBuildAdditionsContent.AppendLine("\t\t}");
				gradleBuildAdditionsContent.AppendLine("\t}");
			}

			gradleBuildAdditionsContent.AppendLine("\tbuildTypes {");
			gradleBuildAdditionsContent.AppendLine("\t\trelease {");
			gradleBuildAdditionsContent.AppendLine("\t\t\tsigningConfig signingConfigs.release");
			if (gradlePropertiesUPL.Contains("DISABLE_MINIFY=1", StringComparison.Ordinal))
			{
				gradleBuildAdditionsContent.AppendLine("\t\t\tminifyEnabled false");
			}
			else
			{
				gradleBuildAdditionsContent.AppendLine("\t\t\tminifyEnabled true");
			}
			if (gradlePropertiesUPL.Contains("DISABLE_PROGUARD=1", StringComparison.Ordinal))
			{
				gradleBuildAdditionsContent.AppendLine("\t\t\tuseProguard false");
			}
			else
			{
				gradleBuildAdditionsContent.AppendLine("\t\t\tproguardFiles getDefaultProguardFile('proguard-android.txt'), 'proguard-rules.pro'");
			}
			gradleBuildAdditionsContent.AppendLine("\t\t}");
			gradleBuildAdditionsContent.AppendLine("\t\tdebug {");
			gradleBuildAdditionsContent.AppendLine("\t\t\tdebuggable true");
			if (hasCustomDebugKeystore)
			{
				gradleBuildAdditionsContent.AppendLine("\t\t\tsigningConfig signingConfigs.debug");
			}
			gradleBuildAdditionsContent.AppendLine("\t\t}");
			gradleBuildAdditionsContent.AppendLine("\t}");
			gradleBuildAdditionsContent.AppendLine("}");

			string buildGradleAdditionsDefault = "";
			if (javaPerfettoMarkers)
			{
				buildGradleAdditionsDefault = @"
dependencies.implementation('androidx.tracing:tracing:1.2.0')
";
			}

			// Add any UPL app buildGradleAdditions
			gradleBuildAdditionsContent.Append(_upl.ProcessPluginNode(ndkArch, "buildGradleAdditions", buildGradleAdditionsDefault));

			// Append UPL additionalJavaSrcDirs as android.sourceSets.main.java.srcDirs entries.
			{
				string additionalJavaSrcDirs = _upl.ProcessPluginNode(ndkArch, "additionalJavaSrcDirs", "");
				List<string> javaSrcDirPaths = [.. additionalJavaSrcDirs.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries).Select(line => line.Trim()).Where(trimmed => trimmed.Length > 0).Select(trimmed => trimmed.Replace("\\", "/", StringComparison.Ordinal))];
				if (javaSrcDirPaths.Count > 0)
				{
					gradleBuildAdditionsContent.AppendLine("// --- Begin JavaSrcAdditions ---");
					gradleBuildAdditionsContent.AppendLine();
					gradleBuildAdditionsContent.AppendLine("android {");
					gradleBuildAdditionsContent.AppendLine("\tsourceSets.main.java {");
					foreach (string javaSrcDir in javaSrcDirPaths)
					{
						gradleBuildAdditionsContent.AppendLine($"\t\tsrcDir '{javaSrcDir}'");
					}
					gradleBuildAdditionsContent.AppendLine("\t}");
					gradleBuildAdditionsContent.AppendLine("}");
					gradleBuildAdditionsContent.AppendLine("// --- End JavaSrcAdditions ---");
				}
			}

			string gradleBuildAdditionsFilename = Path.Combine(unrealBuildGradleAppPath, "buildAdditions.gradle");
			File.WriteAllText(gradleBuildAdditionsFilename, gradleBuildAdditionsContent.ToString());

			string gradlePropertiesFilename = Path.Combine(unrealBuildGradlePath, "gradle.properties");
			File.WriteAllText(gradlePropertiesFilename, gradleProperties.ToString());

			// Add lint if requested (note depreciation warnings can be suppressed with @SuppressWarnings("deprecation")
			string gradleBaseBuildAdditionsContents = "";
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bEnableLint", out bool enableLint);
			if (enableLint)
			{
				gradleBaseBuildAdditionsContents =
					"allprojects {\n" +
					"\ttasks.withType(JavaCompile) {\n" +
					"\t\toptions.compilerArgs << \"-Xlint:unchecked\" << \"-Xlint:deprecation\"\n" +
					"\t}\n" +
					"}\n\n";
			}

			// Create baseBuildAdditions.gradle from plugins baseBuildGradleAdditions
			string gradleBaseBuildAdditionsFilename = Path.Combine(unrealBuildGradlePath, "baseBuildAdditions.gradle");
			File.WriteAllText(gradleBaseBuildAdditionsFilename, _upl.ProcessPluginNode(ndkArch, "baseBuildGradleAdditions", gradleBaseBuildAdditionsContents));

			// Create buildscriptAdditions.gradle from plugins buildscriptGradleAdditions
			string gradleBuildScriptAdditionsFilename = Path.Combine(unrealBuildGradlePath, "buildscriptAdditions.gradle");
			File.WriteAllText(gradleBuildScriptAdditionsFilename, _upl.ProcessPluginNode(ndkArch, "buildscriptGradleAdditions", ""));
		}

		public bool GetDontBundleLibrariesInAPK(UnrealTargetConfiguration configuration, bool isArchive, bool isFromUAT)
		{
			if (ForceDontBundleLibrariesInAPK.HasValue)
			{
				Logger?.LogInformation("bDontBundleLibrariesInAPK is force set to {ForceDontBundleLibrariesInAPK} via command line option.", ForceDontBundleLibrariesInAPK.Value);
				return ForceDontBundleLibrariesInAPK.Value;
			}

			if (FastIterate)
			{
				return true;
			}

			// Deprecated in 5.7, remove everything below in 5.9 and just return FastIterate
			// this feature requires extra step to install the app besides just .apk install
			// limit where the feature is enabled because we're not in control of deployment step but in VS/AGDE and UAT
			if (!(FromMSBuild || isFromUAT))
			{
				Logger?.LogInformation("bDontBundleLibrariesInAPK is set to false, due to not called from MSBuild or UAT (bFromMSBuild={FromMSBuild}, bIsFromUAT={IsFromUAT}), use \"-ForceDontBundleLibrariesInAPK=true\" to override.", FromMSBuild, isFromUAT);
				return false;
			}

			if (configuration == UnrealTargetConfiguration.Shipping)
			{
				Logger?.LogInformation("bDontBundleLibrariesInAPK is set to false, due to a shipping build.");
				return false;
			}

			if (isArchive)
			{
				Logger?.LogInformation("bDontBundleLibrariesInAPK is set to false, due to an archive build.");
				return false;
			}

			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(ProjectFile), UnrealTargetPlatform.Android);
			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bDontBundleLibrariesInAPK", out bool dontBundleLibrariesInAPK);
			Logger?.LogInformation("bDontBundleLibrariesInAPK is set to {DontBundleLibrariesInAPK}, based on AndroidRuntimeSettings.", dontBundleLibrariesInAPK);
			return dontBundleLibrariesInAPK;
		}

		private static bool GetJavaPerfettoMarkers(ConfigHierarchy ini, UnrealTargetConfiguration configuration, bool distribution)
		{
			// Ship for distribution should not include markers
			if (distribution && configuration == UnrealTargetConfiguration.Shipping)
			{
				return false;
			}

			ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bJavaPerfettoMarkers", out bool javaPerfettoMarkers);
			return javaPerfettoMarkers;
		}

		// Architecture remapping
		private static readonly Dictionary<string, string> s_archRemapping = new()
		{
			{"arm64-v8a", "arm64"},
			{"x86_64", "x64"}
		};

		private static string GetIntermediateAndroidPath(string projectDirectory)
		{
			return Path.Combine(projectDirectory, "Intermediate", "Android");
		}

		private static string GetBuildTypeFilePath(string intermediateAndroidPath)
		{
			return Path.Combine(intermediateAndroidPath, "BuildType.txt");
		}

		public static void InvalidatePackaging(DirectoryReference projectDirectory)
		{
			string intermediateAndroidPath = GetIntermediateAndroidPath(projectDirectory.FullName);
			Directory.CreateDirectory(intermediateAndroidPath);
			File.WriteAllText(GetBuildTypeFilePath(intermediateAndroidPath), String.Empty);
		}

		[SuppressMessage("Maintainability", "CA1505:Avoid unmaintainable code", Justification = "@TODO Refactor into smaller methods")]
		private void MakeApk(AndroidToolChain toolChain, string projectName, TargetType inTargetType, string projectDirectory, string outputPath, string engineDirectory, bool forDistribution, string cookFlavor,
			UnrealTargetConfiguration configuration, bool makeSeparateApks, bool disallowPackagingDataInApk, bool disallowExternalFilesDir, bool skipGradleBuild, bool isArchive, bool isFromUAT)
		{
			Logger.LogInformation("");
			Logger.LogInformation("===={Time}====PREPARING TO MAKE APK=================================================================", DateTime.Now.ToString());

			if (_architectures == null)
			{
				throw new BuildException("Called MakeApk without first calling SetAndroidPluginData");
			}

			// a Windows-style GRADLE_USER_HOME (e.g. "$(RootDir)\gradle" from a shared build machine config) breaks Gradle on other hosts:
			// it creates the literal backslash directory but launches its daemon from the forward-slash path, which fails with error=2
			if (!OperatingSystem.IsWindows())
			{
				string? gradleUserHome = Environment.GetEnvironmentVariable("GRADLE_USER_HOME");
				if (gradleUserHome != null && gradleUserHome.Contains('\\', StringComparison.Ordinal))
				{
					string normalizedGradleUserHome = gradleUserHome.Replace('\\', '/');
					Logger.LogInformation("Replacing backslashes in GRADLE_USER_HOME: {GradleUserHome} -> {NormalizedGradleUserHome}", gradleUserHome, normalizedGradleUserHome);
					Environment.SetEnvironmentVariable("GRADLE_USER_HOME", normalizedGradleUserHome);
				}
			}

			// we do not need to really build an engine UnrealGame.apk so short-circuit it
			if (!FastIterate &&
				!ForceAPKGeneration &&
				projectName == "UnrealGame" &&
				outputPath.Replace("\\", "/", StringComparison.Ordinal).Contains("/Engine/Binaries/Android/", StringComparison.Ordinal) &&
				Path.GetFileNameWithoutExtension(outputPath).StartsWith("UnrealGame", StringComparison.Ordinal))
			{
				if (!skipGradleBuild)
				{
					/*
					IEnumerable<Tuple<string, string>> TargetList = null;

					TargetList = from Arch in Arches
								from GPUArch in GPUArchitectures
								select Tuple.Create(Arch, GPUArch);

					string DestApkDirectory = Path.Combine(ProjectDirectory, "Binaries/Android");
					string ApkFilename = Path.GetFileNameWithoutExtension(OutputPath).Replace("UnrealGame", ProjectName);

					foreach (Tuple<string, string> target in TargetList)
					{
						string Arch = target.Item1;
						string GPUArchitecture = target.Item2;
						string DestApkName = Path.Combine(DestApkDirectory, ApkFilename + ".apk");
						DestApkName = AndroidToolChain.InlineArchName(DestApkName, Arch, GPUArchitecture);

						// create a dummy APK if doesn't exist
						if (!File.Exists(DestApkName))
						{
							File.WriteAllText(DestApkName, "dummyfile");
						}
					}
					*/
				}
				Logger.LogInformation("APK generation not needed for project {ProjectName} with {OutputPath}", projectName, outputPath);
				Logger.LogInformation("");
				Logger.LogInformation("===={Time}====COMPLETED MAKE APK=======================================================================", DateTime.Now.ToString());
				return;
			}

			if (_upl!.GetLastError() != null)
			{
				throw new BuildException("Cannot make APK with UPL errors");
			}

			// make sure it is cached (clear unused warning)
			string engineVersion = ReadEngineVersion();
			if (engineVersion == null)
			{
				throw new BuildException("No engine version!");
			}

			SetMinimumSDKLevelForGradle();

			// Verify license agreement since we require Gradle
			if (!IsLicenseAgreementValid())
			{
				throw new BuildException("Android SDK license file not found.  Please agree to license in Android project settings in the editor.");
			}

			LogBuildSetup();

			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);

			// bundles disabled for launch-on
			bool enableBundle = BundleEnabled() && !disallowPackagingDataInApk;

			bool isBuildMachine = Unreal.IsBuildMachine();

			bool javaPerfettoMarkers = GetJavaPerfettoMarkers(ini, configuration, forDistribution);

			// do this here so we'll stop early if there is a problem with the SDK API level (cached so later calls will return the same)
			string sdkApiLevel = GetSdkApiLevel(toolChain);
			string buildToolsVersion = GetBuildToolsVersion(toolChain);

			// cache some tools paths
			//string NDKBuildPath = Environment.ExpandEnvironmentVariables("%NDKROOT%/ndk-build" + (OperatingSystem.IsWindows() ? ".cmd" : ""));
			//bool HasNDKPath = File.Exists(NDKBuildPath);

			// set up some directory info
			string intermediateAndroidPath = GetIntermediateAndroidPath(projectDirectory);
			string unrealJavaFilePath = Path.Combine(projectDirectory, "Build", "Android", GetUnrealJavaSrcPath());
			string unrealBuildFilesPath = GetUnrealBuildFilePath(engineDirectory);
			string unrealPreBuiltFilesPath = GetUnrealPreBuiltFilePath(engineDirectory);
			string unrealBuildFilesPath_NFL = GetUnrealBuildFilePath(Path.Combine(engineDirectory, "Restricted", "NotForLicensees"));
			string unrealBuildFilesPath_NR = GetUnrealBuildFilePath(Path.Combine(engineDirectory, "Restricted", "NoRedist"));
			string unrealBuildFilesPath_LA = GetUnrealBuildFilePath(Path.Combine(engineDirectory, "Restricted", "LimitedAccess"));
			string gameBuildFilesPath = Path.Combine(projectDirectory, "Build", "Android");
			string gameBuildFilesPath_NFL = Path.Combine(Path.Combine(projectDirectory, "Restricted", "NotForLicensees"), "Build", "Android");
			string gameBuildFilesPath_NR = Path.Combine(Path.Combine(projectDirectory, "Restricted", "NoRedist"), "Build", "Android");
			string gameBuildFilesPath_LA = Path.Combine(Path.Combine(projectDirectory, "Restricted", "LimitedAccess"), "Build", "Android");

			// get a list of unique architectures enabled for build
			List<(UnrealArch UEArch, string NativeArch)> archs = [.. _architectures.Architectures.Select(x => (x, GetNDKArch(x)))];

			// force create from scratch if on build machine
			bool createFromScratch = isBuildMachine;

			AndroidToolChain.ClangSanitizer sanitizer = toolChain.BuildWithSanitizer();

			// see if last time matches the skipGradle setting
			string buildTypeFilename = GetBuildTypeFilePath(intermediateAndroidPath);
			string buildTypeID = skipGradleBuild ? "Embedded" : "Standalone";

			// hwasan on NDK r26b+ requires wrap.sh that needs to be unpacked
			if (sanitizer != AndroidToolChain.ClangSanitizer.None && (sanitizer != AndroidToolChain.ClangSanitizer.HwAddress || AndroidToolChain.HasEmbeddedHWASanSupport()))
			{
				buildTypeID += sanitizer.ToString() + "Sanitizer";
			}
			else if (EnableScudoMemoryTracing)
			{
				buildTypeID += sanitizer.ToString() + "ScudoMemoryTrace";
			}
			if (File.Exists(buildTypeFilename))
			{
				string buildTypeContents = File.ReadAllText(buildTypeFilename);
				if (buildTypeID != buildTypeContents)
				{
					Logger.LogInformation("Build type changed, forcing clean");
					createFromScratch = true;
				}
			}

			// force cleanup if older UE4 project
			if (File.Exists(Path.Combine(intermediateAndroidPath, "arm64", "jni", "arm64-v8a", "libUE4.so")) ||
				File.Exists(Path.Combine(intermediateAndroidPath, "x64", "jni", "x86_64", "libUE4.so")))
			{
				Logger.LogInformation("Old version of library .so found, forcing clean");
				createFromScratch = true;
			}

			// check if the enabled plugins has changed
			string pluginListFilename = Path.Combine(intermediateAndroidPath, "ActiveUPL.txt");
			string pluginListContents = _activeUPLFiles.ToString();
			if (File.Exists(pluginListFilename))
			{
				string previousPluginListContents = File.ReadAllText(pluginListFilename);
				if (pluginListContents != previousPluginListContents)
				{
					Logger.LogInformation("Active UPL files changed, forcing clean");
					createFromScratch = true;
				}
			}

			// Check if bEnableBundle changed
			string buildSettingsCacheFile = Path.Combine(intermediateAndroidPath, "UEBuildSettings.txt");
			if (!createFromScratch)
			{
				if (File.Exists(buildSettingsCacheFile))
				{
					const string Key = "bEnableBundle=";
					string? line = File.ReadAllLines(buildSettingsCacheFile).FirstOrDefault(line => line.StartsWith(Key, StringComparison.Ordinal));
					if (line != null && !line[Key.Length..].Equals(enableBundle ? "True" : "False", StringComparison.Ordinal))
					{
						createFromScratch = true;
					}
				}
			}

			if (createFromScratch)
			{
				Logger.LogInformation("Cleaning {IntermediateAndroidPath}", intermediateAndroidPath);
				DeleteDirectory(intermediateAndroidPath, Logger);
				Directory.CreateDirectory(intermediateAndroidPath);
			}

			if (!System.IO.Directory.Exists(intermediateAndroidPath))
			{
				System.IO.Directory.CreateDirectory(intermediateAndroidPath);
			}

			// write enabled plugins list
			File.WriteAllText(pluginListFilename, pluginListContents);

			// write build type
			File.WriteAllText(buildTypeFilename, buildTypeID);

			// cache if we want data in the Apk
			bool packageDataInsideApk = !disallowPackagingDataInApk && GetPackageDataInsideApk();
			bool disableVerifyOBBOnStartUp = NoObbs || DisableVerifyOBBOnStartUp();
			bool useExternalFilesDir = UseExternalFilesDir(disallowExternalFilesDir);

			// Generate Java files
			string packageName = GetPackageName(projectName);
			string templateDestinationBase = Path.Combine(projectDirectory, "Build", "Android", "src", packageName.Replace('.', Path.DirectorySeparatorChar));
			MakeDirectoryIfRequired(templateDestinationBase);

			// We'll be writing the OBB data into the same location as the download service files
			string unrealOBBDataFileName = GetUnrealJavaOBBDataFileName(templateDestinationBase);
			string unrealDownloadShimFileName = GetUnrealJavaDownloadShimFileName(unrealJavaFilePath);

			// Template generated files
			string javaTemplateSourceDir = GetUnrealTemplateJavaSourceDir(engineDirectory);
			// LINQ query is subsequently used multiple times, so must copy results
			TemplateFile[] templates = [.. (from template in Directory.EnumerateFiles(javaTemplateSourceDir, "*.template")
												  let RealName = Path.GetFileNameWithoutExtension(template)
												  select new TemplateFile(sourceFile: template, destinationFile: GetUnrealTemplateJavaDestination(templateDestinationBase, RealName)))];

			// Generate the OBB and Shim files here
			string obbFileLocation = projectDirectory + "/Saved/StagedBuilds/Android" + cookFlavor + ".obb";
			string patchFileLocation = projectDirectory + "/Saved/StagedBuilds/Android" + cookFlavor + ".patch.obb";
			bool requiresOBB = RequiresOBB(disallowPackagingDataInApk, obbFileLocation);
			List<string> requiredOBBFiles = NoObbs ? [] : [obbFileLocation];
			if (!NoObbs && File.Exists(patchFileLocation))
			{
				requiredOBBFiles.Add(patchFileLocation);
			}

			// Generate the OBBData.java file if out of date (can skip rewriting it if packaging inside Apk in some cases)
			// Note: this may be replaced per architecture later if store version is different
			WriteJavaOBBDataFile(unrealOBBDataFileName, packageName, requiredOBBFiles, cookFlavor, !NoObbs && packageDataInsideApk, _architectures.Architectures[0]);

			// Make sure any existing proguard file in project is NOT used (back it up)
			string projectBuildProguardFile = Path.Combine(gameBuildFilesPath, "proguard-project.txt");
			if (File.Exists(projectBuildProguardFile))
			{
				string projectBackupProguardFile = Path.Combine(gameBuildFilesPath, "proguard-project.backup");
				File.Move(projectBuildProguardFile, projectBackupProguardFile);
			}

			WriteJavaDownloadSupportFiles(unrealDownloadShimFileName, templates, new Dictionary<string, string>{
				{ "$$GameName$$", projectName },
				{ "$$PublicKey$$", GetPublicKey() },
				{ "$$PackageName$$",packageName }
			});

			// Sometimes old files get left behind if things change, so we'll do a clean up pass
			foreach ((UnrealArch unrealArch, string _) in archs)
			{
				string unrealBuildPath = Path.Combine(intermediateAndroidPath, unrealArch.ToString());

				string cleanUpBaseDir = Path.Combine(projectDirectory, "Build", "Android", "src");
				string immediateBaseDir = Path.Combine(unrealBuildPath, "src");
				IEnumerable<string> files = Directory.EnumerateFiles(cleanUpBaseDir, "*.java", SearchOption.AllDirectories);

				Logger.LogInformation("Cleaning up files based on template dir {TemplateDestinationBase}", templateDestinationBase);

				// Make a set of files that are okay to clean up
				HashSet<string> cleanFiles = ["DownloadShim.java", "OBBData.java"];
				foreach (TemplateFile template in templates)
				{
					cleanFiles.Add(Path.GetFileName(template.DestinationFile));
				}

				foreach (string filename in files)
				{
					// keep the shim if it is in the right place
					if (filename == unrealDownloadShimFileName)
					{
						continue;
					}

					string filePath = Path.GetDirectoryName(filename)!;  // grab the file's path
					if (filePath != templateDestinationBase)             // and check to make sure it isn't the same as the Template directory we calculated earlier
					{
						// Only delete the files in the cleanup set
						if (!cleanFiles.Contains(Path.GetFileName(filename)))
						{
							continue;
						}

						Logger.LogInformation("Cleaning up file {File}", filename);
						SafeDeleteFile(filename, false);

						// Check to see if this file also exists in our target destination, and if so delete it too
						string destFilename = Path.Combine(immediateBaseDir, Utils.MakePathRelativeTo(filename, cleanUpBaseDir));
						if (File.Exists(destFilename))
						{
							Logger.LogInformation("Cleaning up file {DestFilename}", destFilename);
							SafeDeleteFile(destFilename, false);
						}
					}
				}

				// Directory clean up code (Build/Android/src)
				try
				{
					IEnumerable<string> baseDirectories = Directory.EnumerateDirectories(cleanUpBaseDir, "*", SearchOption.AllDirectories).OrderByDescending(x => x);
					foreach (string directory in baseDirectories)
					{
						if (Directory.Exists(directory) && Directory.GetFiles(directory, "*.*", SearchOption.AllDirectories).Length == 0)
						{
							Logger.LogInformation("Cleaning Directory {Directory} as empty.", directory);
							Directory.Delete(directory, true);
						}
					}
				}
				catch (Exception)
				{
					// likely System.IO.DirectoryNotFoundException, ignore it
				}

				// Directory clean up code (Intermediate/APK/src)
				try
				{
					IEnumerable<string> immediateDirectories = Directory.EnumerateDirectories(immediateBaseDir, "*", SearchOption.AllDirectories).OrderByDescending(x => x);
					foreach (string directory in immediateDirectories)
					{
						if (Directory.Exists(directory) && Directory.GetFiles(directory, "*.*", SearchOption.AllDirectories).Length == 0)
						{
							Logger.LogInformation("Cleaning Directory {Directory} as empty.", directory);
							Directory.Delete(directory, true);
						}
					}
				}
				catch (Exception)
				{
					// likely System.IO.DirectoryNotFoundException, ignore it
				}
			}

			bool dontBundleLibrariesInAPK = GetDontBundleLibrariesInAPK(configuration, isArchive, isFromUAT);

			string zenProjectStoreFileName = Path.Combine(Path.GetDirectoryName(obbFileLocation)!, Path.GetFileNameWithoutExtension(obbFileLocation), "ue.projectstore");
			bool usesZenStreaming = File.Exists(zenProjectStoreFileName);

			// check to see if any "meta information" is newer than last time we build
			IoHash templatesHashCode = GenerateTemplatesHashCode(new DirectoryReference(engineDirectory));
			string currentBuildSettings = GetAllBuildSettings(toolChain, _upl!, forDistribution, makeSeparateApks, packageDataInsideApk, disableVerifyOBBOnStartUp, useExternalFilesDir, enableBundle, dontBundleLibrariesInAPK, usesZenStreaming, templatesHashCode, requiresOBB);

			// do we match previous build settings?
			bool buildSettingsMatch = true;

			// get application name and whether it changed, needing to force repackage
			string? applicationDisplayName;
			if (CheckApplicationName(Path.Combine(intermediateAndroidPath, s_archRemapping[archs[0].NativeArch]), projectName, out applicationDisplayName))
			{
				buildSettingsMatch = false;
				Logger.LogInformation("Application display name is different than last build, forcing repackage.");
			}

			// if the manifest matches, look at other settings stored in a file
			if (buildSettingsMatch)
			{
				if (File.Exists(buildSettingsCacheFile))
				{
					string previousBuildSettings = File.ReadAllText(buildSettingsCacheFile);
					if (previousBuildSettings != currentBuildSettings)
					{
						buildSettingsMatch = false;
						Logger.LogInformation("Previous .apk file(s) were made with different build settings, forcing repackage.");
					}
				}
			}

			// only check input dependencies if the build settings already match (if we don't run gradle, there is no Apk file to check against)
			if (buildSettingsMatch && !skipGradleBuild)
			{
				// check if so's are up to date against various inputs
				List<string> javaFiles =
				[
					unrealOBBDataFileName,
					unrealDownloadShimFileName,
					// Add the generated files too
					.. from t in templates select t.SourceFile,
					.. from t in templates select t.DestinationFile,
				];

				buildSettingsMatch = CheckDependencies(_architectures, projectName, projectDirectory, intermediateAndroidPath,
					unrealBuildFilesPath, gameBuildFilesPath, javaFiles, cookFlavor, outputPath,
					makeSeparateApks, packageDataInsideApk, dontBundleLibrariesInAPK);

			}

			string commandLineSourceFileName = Path.Combine(Path.GetDirectoryName(obbFileLocation)!, Path.GetFileNameWithoutExtension(obbFileLocation), "UECommandLine.txt");
			string commandLineCacheFileName = Path.Combine(intermediateAndroidPath, "UECommandLine.txt");
			if (buildSettingsMatch)
			{
				bool commandLineMatch =
					(!File.Exists(commandLineSourceFileName) && !File.Exists(commandLineCacheFileName)) ||
					BinaryFileEquals(commandLineSourceFileName, commandLineCacheFileName);
				if (!commandLineMatch)
				{
					buildSettingsMatch = false;
					Logger.LogInformation("Previous .apk file(s) were made with different stage/apk command line, forcing repackage.");
				}
			}

			// Initialize UPL contexts for each architecture enabled
			_upl.SetGlobalContextVariable("AndroidPackageName", packageName);
			_upl.SetGlobalContextVariable("CookFlavor", cookFlavor);

			// NDK location and host toolchain directory, so UPL files can reach prebuilt NDK libraries
			string? ndkRoot = AndroidPlatformSDK.GetNDKRoot(Logger);
			if (!String.IsNullOrEmpty(ndkRoot))
			{
				_upl.SetGlobalContextVariable("NDKRoot", ndkRoot.Replace("\\", "/", StringComparison.Ordinal));
			}
			_upl.SetGlobalContextVariable("HostPlatform", GetPlatformNDKHostName());

			_upl.Init(archs.Select(x => x.NativeArch), forDistribution, engineDirectory, intermediateAndroidPath, projectDirectory, configuration.ToString(), skipGradleBuild, perArchBuildDir: true, archRemapping: s_archRemapping, configPluginDirectories: _configPluginDirectories);
			

			Dictionary<string, int> ndkArchToCompileSDK = [];
			foreach ((UnrealArch _, string ndkArch) in archs)
			{
				// check if any plugins want to increase the required compile SDK version
				string compileSDKVersion = sdkApiLevel.Replace("android-", "", StringComparison.Ordinal);
				string compileSDKMin = _upl.ProcessPluginNode(ndkArch, "minimumSDKAPI", "");
				int compileSDKVersionInt = _minimumSDKLevel;
				if (!Int32.TryParse(compileSDKVersion, out compileSDKVersionInt))
				{
					Logger.LogError("Failed to parse SDK version from text '{SDKVersion}'", compileSDKVersion);
				}

				if (!String.IsNullOrEmpty(compileSDKMin))
				{
					if (!Int32.TryParse(compileSDKVersion, out compileSDKVersionInt))
					{
						compileSDKVersionInt = _minimumSDKLevel;
					}
					bool updatedCompileSDK = false;
					string[] compileSDKLines = compileSDKMin.Split(["\r\n", "\r", "\n"], StringSplitOptions.None);
					foreach (string compileLine in compileSDKLines)
					{
						//string VersionString = CompileLine.Replace("android-", "");
						int versionInt;
						if (Int32.TryParse(compileLine, out versionInt))
						{
							if (versionInt > compileSDKVersionInt)
							{
								compileSDKVersionInt = versionInt;
								updatedCompileSDK = true;
							}
						}
					}
					if (updatedCompileSDK)
					{
						compileSDKVersion = compileSDKVersionInt.ToString();
						Logger.LogInformation("Building Java with SDK API Level 'android-{CompileSDKVersion}' for arch {NDKArch} due to enabled plugin requirements", compileSDKVersion, ndkArch);
					}
				}
				ndkArchToCompileSDK.Add(ndkArch, compileSDKVersionInt);
			}

			Tuple<UnrealArch, string>[] buildList;

			if (!buildSettingsMatch || OnlyGradleGeneration)
			{
				// LINQ query is subsequently used multiple times, so must copy results
				buildList = [.. (from Arch in _architectures.Architectures
							let CompileSDKLevelForArch = ndkArchToCompileSDK[GetNDKArch(Arch)]
							let manifest = GenerateManifest(toolChain, projectName, inTargetType, forDistribution, packageDataInsideApk, gameBuildFilesPath, requiresOBB, disableVerifyOBBOnStartUp, Arch, cookFlavor, useExternalFilesDir, configuration.ToString(), CompileSDKLevelForArch, skipGradleBuild, enableBundle, usesZenStreaming)
							select Tuple.Create(Arch, manifest))];
			}
			else
			{
				// LINQ query is subsequently used multiple times, so must copy results
				buildList = [.. (from Arch in _architectures.Architectures
							let CompileSDKLevelForArch = ndkArchToCompileSDK[GetNDKArch(Arch)]
							let manifestFile = Path.Combine(intermediateAndroidPath, Arch + "_AndroidManifest.xml")
							let manifest = GenerateManifest(toolChain, projectName, inTargetType, forDistribution, packageDataInsideApk, gameBuildFilesPath, requiresOBB, disableVerifyOBBOnStartUp, Arch, cookFlavor, useExternalFilesDir, configuration.ToString(), CompileSDKLevelForArch, skipGradleBuild, enableBundle, usesZenStreaming)
							let OldManifest = File.Exists(manifestFile) ? File.ReadAllText(manifestFile) : ""
							where manifest != OldManifest
							select Tuple.Create(Arch, manifest))];
			}

			List<string> lldbExtraSymbolsDirectories = [];

			// Need to do stripping here because .apk will stay the same during iteration
			if (dontBundleLibrariesInAPK)
			{
				foreach ((UnrealArch arch, string _) in archs)
				{
					string soName = AndroidToolChain.InlineArchName(outputPath, arch);
					FileInfo soFile = new(soName);
					if (!soFile.Exists)
					{
						Logger.LogWarning("Did not find compiled .so [{SOName}]", soName);
						continue;
					}

					string soNameStripped = Path.Combine(Path.GetDirectoryName(soName)!, Path.GetFileNameWithoutExtension(soName) + "-stripped" + Path.GetExtension(soName));
					FileInfo soFileStripped = new(soNameStripped);
					if (!soFileStripped.Exists || soFileStripped.CreationTime != soFile.CreationTime || soFileStripped.LastWriteTime != soFile.LastWriteTime)
					{
						StripDebugSymbols(soName, soNameStripped, arch, Logger, true);
						soFileStripped.CreationTime = soFile.CreationTime;
						soFileStripped.LastWriteTime = soFile.LastWriteTime;
					}

					// LLDB (in Android Studio and AGDE) needs to see a file that is matching the filename on the device ("libUnreal.so") to resolve symbols,
					// otherwise it will try to download libUnreal.so and fail due to adb pull not having permissions to access it.
					// Newer lldb has "platform.plugin.remote-android.package-name" in lldb to avoid that.
#pragma warning disable CA1308 // Normalize strings to uppercase - file path should be created with the correct case
					string lldbExtraSymbolsDirectory = Path.Combine(intermediateAndroidPath, "LLDBSymbolsLibs", arch.ToString().ToLowerInvariant());
#pragma warning restore CA1308

					Directory.CreateDirectory(lldbExtraSymbolsDirectory);

					Utils.LinkOrCopyIfDifferent(Path.Combine(lldbExtraSymbolsDirectory, "libUnreal.so"), soName);

					lldbExtraSymbolsDirectories.Add(lldbExtraSymbolsDirectory);
				}
			}
			else
			{
				foreach ((UnrealArch arch, string _) in archs)
				{
					string soName = AndroidToolChain.InlineArchName(outputPath, arch);
					string soNameStripped = Path.Combine(Path.GetDirectoryName(soName)!, Path.GetFileNameWithoutExtension(soName) + "-stripped" + Path.GetExtension(soName));
#pragma warning disable CA1308 // Normalize strings to uppercase - file path should use the correct case
					string lldbExtraSymbolsDirectory = Path.Combine(intermediateAndroidPath, "LLDBSymbolsLibs", arch.ToString().ToLowerInvariant());
#pragma warning restore CA1308

					SafeDeleteFile(soNameStripped);
					SafeDeleteFile(Path.Combine(lldbExtraSymbolsDirectory, "libUnreal.so"));
				}
			}

			// Now we have to spin over all the arch/gpu combinations to make sure they all match
			int buildListComboTotal = buildList.Length;
			if (buildListComboTotal == 0 && !OnlyGradleGeneration)
			{
				Logger.LogInformation("Output .apk file(s) are up to date (dependencies and build settings are up to date)");
				return;
			}

			if (BypassGradlePackaging && !enableBundle && !skipGradleBuild && !OnlyGradleGeneration && !createFromScratch)
			{
				Logger.LogInformation("Attempting BypassGradlePackaging");
				int buildListComboRemaining = buildListComboTotal;

				foreach (Tuple<UnrealArch, string> build in buildList)
				{
					UnrealArch arch = build.Item1;
					string manifest = build.Item2;
					string ndkArch = GetNDKArch(arch);

					string unrealBuildPath = Path.Combine(intermediateAndroidPath, arch.ToString());

					Logger.LogInformation("\n===={Time}====PREPARING NATIVE CODE====={Arch}============================================================", DateTime.Now.ToString(), arch);

					string destApkDirectory = Path.Combine(projectDirectory, "Binaries", "Android");
					string sourceSOName = AndroidToolChain.InlineArchName(outputPath, arch);
					// if the source binary was UnrealGame, replace it with the new project name, when re-packaging a binary only build
					string apkFilename = Path.GetFileNameWithoutExtension(outputPath).Replace("UnrealGame", projectName, StringComparison.Ordinal);
					string destApkName = Path.Combine(destApkDirectory, apkFilename + ".apk");

					// As we are always making separate APKs we need to put the architecture into the name
					destApkName = AndroidToolChain.InlineArchName(destApkName, arch);

					if (!File.Exists(sourceSOName))
					{
						throw new BuildException("Can't make an APK without the compiled .so [{0}]", sourceSOName);
					}

					if (!File.Exists(destApkName))
					{
						Logger.LogInformation("Output .apk [{DestApkName}] does not exist, will do full packaging with Gradle", destApkName);
						continue;
					}

					// verify the .so actually changed (this does involve an extra copy, we could always assume it changed for a little more speed)
					bool verifySOChanged = true;
					if (verifySOChanged)
					{
						string jniDirectory = Path.Combine(unrealBuildPath, "jni", ndkArch);
						if (!Directory.Exists(jniDirectory))
						{
							Logger.LogInformation("JNI directory {JNIDirectory} does not exist, will do full packaging with Gradle", jniDirectory);
							continue;
						}

						string finalSOName = Path.Combine(jniDirectory, "libUnreal.so");
						if (!Utils.LinkOrCopyIfDifferent(finalSOName, sourceSOName))
						{
							Logger.LogInformation("{FinalSOName} unchanged, skipping repackage of {DestApkName}", finalSOName, destApkName);
							buildListComboRemaining--;
							continue;
						}
					}

					// strip symbols to make libUnreal.so small enough for packaging
					string strippedSOName = sourceSOName + ".stripped";
					StripDebugSymbols(sourceSOName, strippedSOName, arch, Logger, true);

					Logger.LogInformation("\n===={Time}====PERFORMING FINAL APK PACKAGE OPERATION====={Arch}===========================================", DateTime.Now.ToString(), arch);

					string tempAPK = Path.Combine(destApkDirectory, "TEMP_" + Path.GetFileName(destApkName));
					try
					{
						FileReference destApkFile = new(destApkName);
						FileReference tempApkFile = new(tempAPK);
						FileReference strippedSOFile = new(strippedSOName);
						CopyAPKAndReplaceSO(destApkFile, tempApkFile, strippedSOFile, "lib/" + ndkArch + "/libUnreal.so", Logger);
					}
					catch { }

					// defaults for non-distribution build (debug)
					string keyStore = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".android", "debug.keystore");
					string keyStorePassword = "android";
					string keyAlias = "androiddebugkey";
					string keyPassword = "android";

					// read project settings for keystore information if distribution build (release)
					if (forDistribution)
					{
						ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "KeyStore", out keyStore);
						ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "KeyAlias", out keyAlias);
						ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "KeyStorePassword", out keyStorePassword);
						ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "KeyPassword", out keyPassword);

						if (String.IsNullOrEmpty(keyStore) || String.IsNullOrEmpty(keyAlias) || String.IsNullOrEmpty(keyStorePassword))
						{
							throw new BuildException("DistributionSigning settings are not all set. Check the DistributionSettings section in the Android tab of Project Settings");
						}

						if (String.IsNullOrEmpty(keyPassword) || keyPassword == "_sameaskeystore_")
						{
							keyPassword = keyStorePassword;
						}

						keyStore = Path.Combine(unrealBuildPath, keyStore);
					}
					else
					{
						string debugKeyAlias, debugKeyStore, debugKeyStorePassword, debugKeyPassword;
						ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "DebugKeyStore", out debugKeyStore);
						ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "DebugKeyAlias", out debugKeyAlias);
						ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "DebugKeyStorePassword", out debugKeyStorePassword);
						ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "DebugKeyPassword", out debugKeyPassword);

						if (!String.IsNullOrEmpty(debugKeyStore) && !String.IsNullOrEmpty(debugKeyAlias) && !String.IsNullOrEmpty(debugKeyStorePassword))
						{
							Logger.LogInformation("Using custom debug keystore {KeyStore}", debugKeyStore);

							keyStore = Path.Combine(unrealBuildPath, debugKeyStore);
							keyAlias = debugKeyAlias;
							keyStorePassword = debugKeyStorePassword;
							keyPassword = debugKeyPassword;
							if (String.IsNullOrEmpty(keyPassword) || keyPassword == "_sameaskeystore_")
							{
								keyPassword = keyStorePassword;
							}
						}
						else if (!String.IsNullOrEmpty(debugKeyStore) || !String.IsNullOrEmpty(debugKeyAlias) || !String.IsNullOrEmpty(debugKeyStorePassword))
						{
							throw new BuildException("Debug signing settings are not all or none set. Check the DistributionSettings section in the Android tab of Project Settings");
						}
						else
						{
							Logger.LogInformation("Using default keystore");
						}
					}

					// Make sure the keystore file exists
					if (!File.Exists(keyStore))
					{
						throw new BuildException("Keystore file is missing. Check the DistributionSettings section in the Android tab of Project Settings");
					}

					Logger.LogInformation("Applying apksigner to apk...");
					try
					{
						toolChain.SignApk(new FileReference(tempAPK), new FileReference(destApkName), keyStore, keyStorePassword, keyAlias, keyPassword);
					}
					finally
					{
						SafeDeleteFile(tempAPK);
						SafeDeleteFile(destApkName + ".idsig");
						SafeDeleteFile(strippedSOName);
					}

					// copy .so with symbols if requested
					ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bBuildWithHiddenSymbolVisibility", out bool buildWithHiddenSymbolVisibility);
					ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bSaveSymbols", out bool saveSymbols);
					// Deprecated check of bBuildWithHiddenSymbolVisibility. Remove in 5.8+
					if (buildWithHiddenSymbolVisibility || saveSymbols)
					{
						// Copy .so with symbols to 
						int storeVersion = GetStoreVersion(enableBundle ? null : arch);
						string symbolSODirectory = Path.Combine(destApkDirectory, projectName + "_Symbols_v" + storeVersion + "/" + projectName + arch);
						string symbolifiedSOPath = Path.Combine(symbolSODirectory, "libUnreal.so");
						MakeDirectoryIfRequired(symbolifiedSOPath);
						Logger.LogInformation("Writing symbols to {SymbolifiedSOPath}", symbolifiedSOPath);

						Utils.HardLinkOrCopyIfDifferent(symbolifiedSOPath, sourceSOName);
					}

					buildListComboRemaining--;
				}

				if (buildListComboRemaining == 0)
				{
					Logger.LogInformation("\n===={Time}====COMPLETED MAKE APK=======================================================================", DateTime.Now.ToString());
					return;
				}
			}

			// at this point, we can write out the cached build settings to compare for a next build
			File.WriteAllText(buildSettingsCacheFile, currentBuildSettings);
			if (File.Exists(commandLineSourceFileName))
			{
				CopyIfDifferent(commandLineSourceFileName, commandLineCacheFileName, true, true);
			}
			else
			{
				SafeDeleteFile(commandLineCacheFileName);
			}

			// make up a dictionary of strings to replace in xml files (strings.xml)
			Dictionary<string, string> replacements = new()
			{
				{"${EXECUTABLE_NAME}", applicationDisplayName!},
				{"${PY_VISUALIZER_PATH}", Path.GetFullPath(Path.Combine(engineDirectory, "Extras", "LLDBDataFormatters", "UEDataFormatters_2ByteChars.py"))},
				{"${IDEA_RUN_CONFIGURATION_SYMBOL_PATHS}", String.Join("", lldbExtraSymbolsDirectories.Select(x => $"\n\t\t\t<symbol_dirs symbol_path=\"{x}\" />"))}
			};

			// steps run for each build combination (note: there should only be one GPU in future)
			foreach (Tuple<UnrealArch, string> build in buildList)
			{
				UnrealArch arch = build.Item1;
				string manifest = build.Item2;
				string ndkArch = GetNDKArch(arch);

				int compileSDKLevelForArch = ndkArchToCompileSDK[ndkArch];
				string compileSDKVersion = compileSDKLevelForArch.ToString();

				_upl.SetGlobalContextVariable("CompileSDK", compileSDKVersion);

				Logger.LogInformation("\n===={Time}====PREPARING NATIVE CODE====={Arch}============================================================", DateTime.Now.ToString(), arch);

				string unrealBuildPath = Path.Combine(intermediateAndroidPath, arch.ToString());
				string unrealBuildGradlePath = Path.Combine(unrealBuildPath, "gradle");

				bool inApkAssetChange = false;
				if (!NoObbs)
				{
					// If we are packaging for Amazon then we need to copy the  file to the correct location
					Logger.LogInformation("bPackageDataInsideApk = {PackageDataInsideApk}", packageDataInsideApk);
					if (packageDataInsideApk)
					{
						Logger.LogInformation("Obb location {ObbFileLocation}", obbFileLocation);
						string obbFileDestination = unrealBuildPath + "/assets";
						Logger.LogInformation("Obb destination location {ObbFileDestination}", obbFileDestination);
						if (File.Exists(obbFileLocation))
						{
							Directory.CreateDirectory(unrealBuildPath);
							Directory.CreateDirectory(obbFileDestination);
							Logger.LogInformation("Obb file exists...");
							string destFileName = Path.Combine(obbFileDestination, "main.obb.png"); // Need a rename to turn off compression
							string srcFileName = obbFileLocation;
							inApkAssetChange = CopyIfDifferent(srcFileName, destFileName, true, false);
						}
					}
					else // try to remove the file it we aren't packaging inside the APK
					{
						string obbFileDestination = unrealBuildPath + "/assets";
						string destFileName = Path.Combine(obbFileDestination, "main.obb.png");
						inApkAssetChange = SafeDeleteFile(destFileName);
					}
				}

				if (inApkAssetChange)
				{
					// Workaround for Gradle bug whereby a change in the contents of assets triggers a patch build whereby main.obb.png is duplicated in the APK causing the APK to grow in size. 
					// Workaround deletes existing Gradle output APK to rebuild when main.obb.png is modified or deleted.
					string gradleConfig = forDistribution ? "release" : "debug";
					string gradeOutAPK = Path.Combine(unrealBuildGradlePath, "app", "build", "outputs", "apk", gradleConfig, "app-" + gradleConfig + ".apk");
					SafeDeleteFile(gradeOutAPK);
				}
				
				// See if we need to stage a UECommandLine.txt file in assets
				string commandLineDestFileName = Path.Combine(unrealBuildPath, "assets", "UECommandLine.txt");
				if (File.Exists(commandLineSourceFileName))
				{
					Directory.CreateDirectory(unrealBuildPath);
					Directory.CreateDirectory(Path.Combine(unrealBuildPath, "assets"));
					Console.WriteLine("UnrealCommandLine.txt exists...");
					CopyIfDifferent(commandLineSourceFileName, commandLineDestFileName, true, true);
				}
				else // try to remove the file if we aren't packaging one
				{
					SafeDeleteFile(commandLineDestFileName);
				}

				// check for Android Studio project being setup for packaging the apk/debug. If this exists then we have setup and
				//Android studio project that we intend to use to finish making the APK or for debugging.
				string gradleAppImlFilename = Path.Combine(unrealBuildGradlePath, ".idea", "modules", "app.iml");
				bool hasAndroidStudioProject = File.Exists(gradleAppImlFilename);

				// We need to filter out copying over our gradle files and stomping the existing gradle project if we plan to use 
				// the existing AndroidStudio project to build our APK and/or Debug.
				string[]? excludeFolders = null;
				if (hasAndroidStudioProject)
				{
					//Path.Combine(UnrealBuildFilesPath, "gradle")
					excludeFolders = ["gradle", ".gradle", ".idea", "app", "runConfigurations"];
				}

				//Copy build files to the intermediate folder in this order (later overrides earlier):
				//	- Shared Engine
				//  - Shared Engine NoRedist (for Epic secret files)
				//  - Game
				//  - Game NoRedist (for Epic secret files)
				CopyFileDirectory(unrealBuildFilesPath, unrealBuildPath, replacements, excludeFolders);
				CopyFileDirectory(unrealBuildFilesPath_NFL, unrealBuildPath, replacements, excludeFolders);
				CopyFileDirectory(unrealBuildFilesPath_NR, unrealBuildPath, replacements, excludeFolders);
				CopyFileDirectory(unrealBuildFilesPath_LA, unrealBuildPath, replacements, excludeFolders);
				CopyFileDirectory(gameBuildFilesPath, unrealBuildPath, replacements, excludeFolders);
				CopyFileDirectory(gameBuildFilesPath_NFL, unrealBuildPath, replacements, excludeFolders);
				CopyFileDirectory(gameBuildFilesPath_NR, unrealBuildPath, replacements, excludeFolders);
				CopyFileDirectory(gameBuildFilesPath_LA, unrealBuildPath, replacements, excludeFolders);

				if (NoObbs || !packageDataInsideApk)
				{
					// Try to remove main.obb.png file if we don't want OBBs
					SafeDeleteFile(Path.Combine(unrealBuildPath, "assets", "main.obb.png"));
				}
				
				// Parse Gradle filters (may have been replaced by above copies)
				ParseFilterFile(Path.Combine(unrealBuildPath, "GradleFilter.txt"));

				//Generate Gradle AAR dependencies
				GenerateGradleAARImports(engineDirectory, unrealBuildPath, archs.Select(x => x.NativeArch));

				//Now validate GooglePlay app_id if enabled
				ValidateGooglePlay(unrealBuildPath);

				//determine which orientation requirements this app has
				bool needLandscape = false;
				bool needPortrait = false;
				DetermineScreenOrientationRequirements(archs[0].NativeArch, out needPortrait, out needLandscape);

				//Now keep the splash screen images matching orientation requested
				PickSplashScreenOrientation(cookFlavor, unrealBuildPath, needPortrait, needLandscape);

				//Similarly, keep only the downloader screen image matching the orientation requested
				PickDownloaderScreenOrientation(unrealBuildPath, needPortrait, needLandscape);

				// use Gradle for compile/package
				string unrealBuildGradleAppPath = Path.Combine(unrealBuildGradlePath, "app");
				string unrealBuildGradleMainPath = Path.Combine(unrealBuildGradleAppPath, "src", "main");

				// Write the manifest to the correct locations (cache and real)
				File.WriteAllText(Path.Combine(intermediateAndroidPath, arch + "_AndroidManifest.xml"), manifest);
				File.WriteAllText(Path.Combine(unrealBuildPath, "AndroidManifest.xml"), manifest);

				// Check if included SplashActivity in AndroidManifest
				bool hasSplashActivity = manifest.Contains("com.epicgames.unreal.SplashActivity", StringComparison.Ordinal);

				// copy prebuild plugin files
				_upl.ProcessPluginNode(ndkArch, "prebuildCopies", "");

				XDocument additionalBuildPathFilesDoc = new(new XElement("files"));
				_upl.ProcessPluginNode(ndkArch, "additionalBuildPathFiles", "", ref additionalBuildPathFilesDoc);

				// Generate the OBBData.java file since different architectures may have different store version
				unrealOBBDataFileName = GetUnrealJavaOBBDataFileName(Path.Combine(unrealBuildPath, "src", packageName.Replace('.', Path.DirectorySeparatorChar)));
				WriteJavaOBBDataFile(unrealOBBDataFileName, packageName, requiredOBBFiles, cookFlavor, packageDataInsideApk, arch);

				// we don't actually need the SO for the bSkipGradleBuild case
				string? sourceSOName = null;
				string destApkDirectory = Path.Combine(projectDirectory, "Binaries", "Android");
				// If OutputPath is not at the same level with DestApkDirectory, then the target was built with binary subfolder
				string? outputDirectory = Path.GetDirectoryName(outputPath);
				if (outputDirectory != null && Path.GetRelativePath(destApkDirectory, outputDirectory) != outputDirectory)
				{
					// only override if not UnrealGame (BluePrint project)
					if (!Path.GetFileName(outputPath).StartsWith("UnrealGame", StringComparison.Ordinal))
					{
						destApkDirectory = outputDirectory;
					}
				}
				string? destApkName = null;
				if (skipGradleBuild)
				{
					sourceSOName = outputPath;
					if (!File.Exists(sourceSOName))
					{
						Logger.LogWarning("Did not find compiled .so [{SourceSOName}]", sourceSOName);
					}
				}
				else if (dontBundleLibrariesInAPK)
				{
					sourceSOName = AndroidToolChain.InlineArchName(outputPath, arch);
					string sourceSONameStripped = Path.Combine(Path.GetDirectoryName(sourceSOName)!, Path.GetFileNameWithoutExtension(sourceSOName) + "-stripped" + Path.GetExtension(sourceSOName));
					if (!OnlyGradleGeneration && !File.Exists(sourceSONameStripped))
					{
						Logger.LogWarning("Did not find compiled .so [{FinalSONameStripped}]", sourceSONameStripped);
					}

					string apkFilename = Path.GetFileNameWithoutExtension(outputPath).Replace("UnrealGame", projectName, StringComparison.Ordinal);
					destApkName = Path.Combine(destApkDirectory, apkFilename + ".apk");

					// As we are always making separate APKs we need to put the architecture into the name
					destApkName = AndroidToolChain.InlineArchName(destApkName, arch);

					bool useAFS = true;
					if (!ini.GetBool("/Script/AndroidFileServerEditor.AndroidFileServerRuntimeSettings", "bEnablePlugin", out useAFS))
					{
						useAFS = true;
					}

					ini.GetString("/Script/AndroidFileServerEditor.AndroidFileServerRuntimeSettings", "SecurityToken", out string afsToken);

					afsToken = String.IsNullOrEmpty(afsToken) ? "" : " -k " + afsToken;

					string afsExecutable = Path.Combine(Unreal.EngineDirectory.ToString(), @"Binaries/DotNET/Android/UnrealAndroidFileTool", GetAFSExecutable(BuildHostPlatform.Current.Platform, Logger));
					string afsArguments = $"-p {packageName}{afsToken}";

					string? soPushScriptLocation = Path.GetDirectoryName(sourceSOName)!;

					string finalSONameStrippedRelative = Path.GetRelativePath(soPushScriptLocation, sourceSONameStripped);

					// MakeApk will not be called in bDontBundleLibrariesInAPK mode, so we need to run stripping outside of it
					string soPushScript = @$"
set ADB=adb
set AFS={afsExecutable.Replace("/", "\\", StringComparison.Ordinal)}
set AFSARGS={afsArguments}
set DEVICE=
if not \""%1\""==\""\"" set DEVICE=-s %1
pushd %~dp0
";
					if (useAFS)
					{
						soPushScript += @$"
%AFS% %DEVICE% %AFSARGS% push {finalSONameStrippedRelative} ""^int/libUnreal.so""
if ""%ERRORLEVEL%"" NEQ ""0"" (exit /b %ERRORLEVEL%)
";
					}
					else
					{
						soPushScript += @$"
%ADB% %DEVICE% push -z lz4 ""{finalSONameStrippedRelative}"" /data/local/tmp/
if ""%ERRORLEVEL%"" NEQ ""0"" (%ADB% %DEVICE% push ""{finalSONameStrippedRelative}"" /data/local/tmp/)
if ""%ERRORLEVEL%"" NEQ ""0"" (exit /b %ERRORLEVEL%)
%ADB% %DEVICE% shell run-as {packageName} mkdir -p ./files
%ADB% %DEVICE% shell run-as {packageName} cp ""/data/local/tmp/{finalSONameStrippedRelative}"" ./files/libUnreal.so
if ""%ERRORLEVEL%"" NEQ ""0"" (exit /b %ERRORLEVEL%)
%ADB% %DEVICE% shell rm ""/data/local/tmp/{finalSONameStrippedRelative}""
";
					}

					soPushScript +=
@"
popd
";
					// name is also used in the AGDE project, see AndroidProjectGenerator.cs
					string soPushScriptName = Path.Combine(Path.GetDirectoryName(sourceSOName)!, "Push_" + Path.GetFileNameWithoutExtension(sourceSOName) + "_so.bat");
					File.WriteAllText(soPushScriptName, soPushScript);

					if (!OnlyGradleGeneration)
					{
						// Remove libUnreal.so from gradle project if any
						string jniDir = unrealBuildPath + "/jni/" + ndkArch;
						string tempFinalSOName = jniDir + "/libUnreal.so";
						SafeDeleteFile(tempFinalSOName);
					}
				}
				else
				{
					sourceSOName = AndroidToolChain.InlineArchName(outputPath, arch);
					// if the source binary was UnrealGame, replace it with the new project name, when re-packaging a binary only build
					string apkFilename = Path.GetFileNameWithoutExtension(outputPath).Replace("UnrealGame", projectName, StringComparison.Ordinal);
					destApkName = Path.Combine(destApkDirectory, apkFilename + ".apk");

					// As we are always making separate APKs we need to put the architecture into the name
					destApkName = AndroidToolChain.InlineArchName(destApkName, arch);

					if (!OnlyGradleGeneration && !File.Exists(sourceSOName))
					{
						throw new BuildException("Can't make an APK without the compiled .so [{0}]", sourceSOName);
					}
					if (!OnlyGradleGeneration && !Directory.Exists(unrealBuildPath + "/jni"))
					{
						throw new BuildException("Can't make an APK without the jni directory [{0}/jni]", unrealBuildFilesPath);
					}

					// Delete the push script if exists
					string soPushScriptName = Path.Combine(Path.GetDirectoryName(destApkName)!, "Push_" + Path.GetFileNameWithoutExtension(destApkName) + "_so.bat");
					SafeDeleteFile(soPushScriptName);

					// clear out libs directory like ndk-build would have
					string libsDir = Path.Combine(unrealBuildPath, "libs");
					DeleteDirectory(libsDir, Logger);
					Directory.CreateDirectory(libsDir);
					
					if (!OnlyGradleGeneration)
					{
						string jniDir = Path.Combine(unrealBuildPath, "jni", ndkArch);
						Directory.CreateDirectory(jniDir);
						Utils.LinkOrCopyIfDifferent(Path.Combine(jniDir, "libUnreal.so"), sourceSOName);
	
						string jniLibsDir = Path.Combine(unrealBuildGradleMainPath, "jniLibs", ndkArch);
						Directory.CreateDirectory(jniLibsDir);
						Utils.LinkOrCopyIfDifferent(Path.Combine(jniLibsDir, "libUnreal.so"), sourceSOName);
					}
				}

				// update GameActivity.java and GameApplication.java if out of date
				UpdateGameActivity(ndkArch, engineDirectory, unrealBuildPath, dontBundleLibrariesInAPK, javaPerfettoMarkers, configuration, hasSplashActivity);
				UpdateGameApplication(ndkArch, engineDirectory, unrealBuildPath, javaPerfettoMarkers, configuration, sourceSOName);

				bool skipLibCpp = false;
				ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bSkipLibCpp", out skipLibCpp);
				if (!skipLibCpp)
				{
					// after ndk-build is called, we can now copy in the stl .so (ndk-build deletes old files)
					// copy libc++_shared.so to library
					CopySTL(unrealBuildPath, ndkArch);
				}
				CopySwappy(unrealBuildPath, ndkArch, configuration);
				CopyPSOService(unrealBuildPath, unrealPreBuiltFilesPath, ndkArch);
				CopyVulkanLayers(unrealBuildPath, ndkArch, configuration.ToString());

				if (sanitizer != AndroidToolChain.ClangSanitizer.None)
				{
					CopyClangSanitizerLib(toolChain, unrealBuildPath, ndkArch, sanitizer);

					if (EnableScudoMemoryTracing)
					{
						throw new BuildException("ScudoMemoryTrace not supported with sanitizer enabled");
					}
				}
				else if (EnableScudoMemoryTracing)
				{
					CopyScudoMemoryTracerLib(unrealBuildPath, arch, ndkArch, packageName);
				}

				// copy postbuild plugin files
				_upl.ProcessPluginNode(ndkArch, "resourceCopies", "");

				CreateAdditonalBuildPathFiles(ndkArch, unrealBuildPath, additionalBuildPathFilesDoc);

				Logger.LogInformation("\n===={Time}====PERFORMING FINAL APK PACKAGE OPERATION====={Arch}===========================================", DateTime.Now.ToString(), arch);

				// stage files into gradle app directory
				string gradleManifest = Path.Combine(unrealBuildGradleMainPath, "AndroidManifest.xml");
				MakeDirectoryIfRequired(gradleManifest);
				CopyIfDifferent(Path.Combine(unrealBuildPath, "AndroidManifest.xml"), gradleManifest, true, true);

				string[] excludes;
				switch (ndkArch)
				{
					default:
					case "arm64-v8a":
						excludes = ["armeabi-v7a", "x86", "x86_64"];
						break;

					case "x86_64":
						excludes = ["armeabi-v7a", "arm64-v8a", "x86"];
						break;
				}

				CleanCopyDirectory(Path.Combine(unrealBuildPath, "jni"), Path.Combine(unrealBuildGradleMainPath, "jniLibs"), excludes);  // has debug symbols
				CleanCopyDirectory(Path.Combine(unrealBuildPath, "libs"), Path.Combine(unrealBuildGradleMainPath, "libs"), excludes);
				if ((sanitizer != AndroidToolChain.ClangSanitizer.None && (sanitizer != AndroidToolChain.ClangSanitizer.HwAddress || AndroidToolChain.HasEmbeddedHWASanSupport())) || EnableScudoMemoryTracing)
				{
					CleanCopyDirectory(Path.Combine(unrealBuildPath, "resources"), Path.Combine(unrealBuildGradleMainPath, "resources"), excludes);
				}

				CleanCopyDirectory(Path.Combine(unrealBuildPath, "assets"), Path.Combine(unrealBuildGradleMainPath, "assets"));
				CleanCopyDirectory(Path.Combine(unrealBuildPath, "res"), Path.Combine(unrealBuildGradleMainPath, "res"));
				CleanCopyDirectory(Path.Combine(unrealBuildPath, "src"), Path.Combine(unrealBuildGradleMainPath, "java"));

				// do any plugin requested copies
				_upl.ProcessPluginNode(ndkArch, "gradleCopies", "");

				// get min and target SDK versions
				int minSDKVersion = 0;
				int targetSDKVersion = 0;
				int ndkLevelInt = 0;
				GetMinTargetSDKVersions(toolChain, _upl, ndkArch, enableBundle, out minSDKVersion, out targetSDKVersion, out ndkLevelInt);

				// move JavaLibs into subprojects
				string javaLibsDir = Path.Combine(unrealBuildPath, "JavaLibs");
				PrepareJavaLibsForGradle(javaLibsDir, unrealBuildGradlePath, minSDKVersion.ToString(), targetSDKVersion.ToString(), ndkArch);

				// Create local.properties
				string localPropertiesFilename = Path.Combine(unrealBuildGradlePath, "local.properties");
				StringBuilder localProperties = new();
//				LocalProperties.AppendLine(string.Format("ndk.dir={0}", Environment.GetEnvironmentVariable("NDKROOT")!.Replace("\\", "/")));
				localProperties.AppendLine(String.Format("sdk.dir={0}", Environment.GetEnvironmentVariable("ANDROID_HOME")!.Replace("\\", "/", StringComparison.Ordinal)));
				File.WriteAllText(localPropertiesFilename, localProperties.ToString());

				CreateGradlePropertiesFiles(toolChain, minSDKVersion, targetSDKVersion, compileSDKVersion, buildToolsVersion, packageName, destApkName, ndkArch,
					unrealBuildFilesPath, gameBuildFilesPath, unrealBuildGradleAppPath, unrealBuildPath, unrealBuildGradlePath, forDistribution, skipGradleBuild, requiredOBBFiles, javaPerfettoMarkers);

				CheckSOInGradleFolderAre16KbCompatible(unrealBuildGradleMainPath);

				if (!skipGradleBuild && !OnlyGradleGeneration)
				{
					string gradleScriptPath = Path.Combine(unrealBuildGradlePath, "gradlew");
					if (!OperatingSystem.IsWindows())
					{
						// fix permissions for Mac/Linux
						Logger.LogInformation("Fix gradlew permissions");
						File.SetUnixFileMode(gradleScriptPath, File.GetUnixFileMode(gradleScriptPath) | UnixFileMode.UserExecute | UnixFileMode.GroupExecute | UnixFileMode.OtherExecute);
					}
					else
					{
						if (CreateRunGradle(unrealBuildGradlePath))
						{
							gradleScriptPath = Path.Combine(unrealBuildGradlePath, "rungradle.bat");
						}
						else
						{
							gradleScriptPath = Path.Combine(unrealBuildGradlePath, "gradlew.bat");
						}
					}

					if (!enableBundle)
					{
						string gradleBuildType = forDistribution ? ":app:assembleRelease" : ":app:assembleDebug";

						// collect optional additional Gradle parameters from plugins
						string gradleOptions = _upl.ProcessPluginNode(ndkArch, "gradleParameters", gradleBuildType); //  "--stacktrace --debug " + GradleBuildType);
						string gradleSecondCallOptions = _upl.ProcessPluginNode(ndkArch, "gradleSecondCallParameters", "");

						// check for Android Studio project, call Gradle if doesn't exist (assume user will build with Android Studio)
						if (!hasAndroidStudioProject)
						{
							// make sure destination exists
							Directory.CreateDirectory(Path.GetDirectoryName(destApkName)!);

							// For build machine, get a list of current java.exe tasks already running to ignore for cleanup
							List<int> previousJavaProcesses = [];
							if (isBuildMachine && OperatingSystem.IsWindows())
							{
								string output;
								int exitCode = RunCommandLineProgramAndReturnResultOutput(unrealBuildGradlePath, "cmd.exe", "/c tasklist.exe /NH /FI \"imagename eq java.exe\"", Logger, out output, "Collecting existing java.exe processes");
								if (exitCode == 0)
								{
									foreach (string taskline in output.Split(["\r\n", "\r", "\n"], StringSplitOptions.None))
									{
										if (taskline.StartsWith("java.exe", StringComparison.Ordinal))
										{
											string processString = taskline.Substring(8).TrimStart();
											processString = processString.Substring(0, processString.IndexOf(' ', StringComparison.Ordinal));
											int processId;
											if (Int32.TryParse(processString, out processId))
											{
												previousJavaProcesses.Add(processId);
											}
										}
									}
								}
							}

							// Use gradle to build the .apk file
							string shellExecutable = OperatingSystem.IsWindows() ? "cmd.exe" : "/bin/sh";
							string shellParametersBegin = OperatingSystem.IsWindows() ? "/c " : "-c '";
							string shellParametersEnd = OperatingSystem.IsWindows() ? "" : "'";
							RunCommandLineProgramWithExceptionAndFiltering(unrealBuildGradlePath, shellExecutable, shellParametersBegin + "\"" + gradleScriptPath + "\" " + gradleOptions + shellParametersEnd, Logger, "Making .apk with Gradle...");

							if (!String.IsNullOrEmpty(gradleSecondCallOptions))
							{
								RunCommandLineProgramWithExceptionAndFiltering(unrealBuildGradlePath, shellExecutable, shellParametersBegin + "\"" + gradleScriptPath + "\" " + gradleSecondCallOptions + shellParametersEnd, Logger, "Additional Gradle steps...");
							}

							// For build machine run a clean afterward to clean up intermediate files (does not remove final APK)
							if (isBuildMachine)
							{
								//GradleOptions = "tasks --all";
								//RunCommandLineProgramWithException(UnrealBuildGradlePath, ShellExecutable, ShellParametersBegin + "\"" + GradleScriptPath + "\" " + GradleOptions + ShellParametersEnd, "Listing all tasks...");

								// on Windows sometimes minifyReleaseWithR8 is keeping a lock on classes.dex so kill java.exe not previously running
								if (OperatingSystem.IsWindows())
								{
									string output;
									int exitCode = RunCommandLineProgramAndReturnResultOutput(unrealBuildGradlePath, "cmd.exe", "/c tasklist.exe /NH /FI \"imagename eq java.exe\"", Logger, out output, "Collecting existing java.exe processes");
									if (exitCode == 0)
									{
										foreach (string taskline in output.Split(["\r\n", "\r", "\n"], StringSplitOptions.None))
										{
											if (taskline.StartsWith("java.exe", StringComparison.Ordinal))
											{
												string processString = taskline.Substring(8).TrimStart();
												processString = processString.Substring(0, processString.IndexOf(' ', StringComparison.Ordinal));
												int processId;
												if (Int32.TryParse(processString, out processId))
												{
													// if not in previous collected list, kill it
													if (!previousJavaProcesses.Contains(processId))
													{
														RunCommandLineProgramAndReturnResultOutput(unrealBuildGradlePath, "cmd.exe", "/c taskkill.exe /PID " + processString + " /T /F", Logger, out output, "Terminate java.exe process");
													}
												}
											}
										}
									}
								}

								gradleOptions = "clean";
								RunCommandLineProgramWithExceptionAndFiltering(unrealBuildGradlePath, shellExecutable, shellParametersBegin + "\"" + gradleScriptPath + "\" " + gradleOptions + shellParametersEnd, Logger, "Cleaning Gradle intermediates...");
							}
						}
						else
						{
							Logger.LogInformation("=============================================================================================");
							Logger.LogInformation("Android Studio project found, skipping Gradle; complete creation of APK in Android Studio!!!!");
							Logger.LogInformation("Delete '{GradleAppImlFilename} if you want to have UnrealBuildTool run Gradle for future runs.", gradleAppImlFilename);
							Logger.LogInformation("=============================================================================================");
						}
					}
				}

				ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bBuildWithHiddenSymbolVisibility", out bool buildWithHiddenSymbolVisibility);
				ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bSaveSymbols", out bool saveSymbols);
				// Deprecated check of bBuildWithHiddenSymbolVisibility and forced bSaveSymbols = true. Remove in 5.8+
				saveSymbols = true;
				if ((buildWithHiddenSymbolVisibility || saveSymbols) && !OnlyGradleGeneration)
				{
					// Copy .so with symbols to 
					int storeVersion = GetStoreVersion(enableBundle ? null : arch);
					string symbolSODirectory = Path.Combine(destApkDirectory, projectName + "_Symbols_v" + storeVersion, projectName + arch);
					string symbolifiedSOPath = Path.Combine(symbolSODirectory, "libUnreal.so");
					MakeDirectoryIfRequired(symbolifiedSOPath);
					Logger.LogInformation("Writing symbols to {SymbolifiedSOPath}", symbolifiedSOPath);

					Utils.HardLinkOrCopyIfDifferent(symbolifiedSOPath, sourceSOName);
				}
			}

			// Deal with generating an App Bundle
			if (enableBundle && !skipGradleBuild && !OnlyGradleGeneration)
			{
				bool combinedBundleOK = true;

				// try to make a combined Gradle project for all architectures (may fail if incompatible configuration)
				string unrealGradleDest = Path.Combine(intermediateAndroidPath, "gradle");

				// start fresh each time for now
				DeleteDirectory(unrealGradleDest, Logger);

				// make sure destination exists
				Directory.CreateDirectory(unrealGradleDest);

				string abiFilter = "";
				string[] javaSrcRootComponents = ["app", "src", "main"];

				// loop through and merge the different architecture gradle directories
				foreach (Tuple<UnrealArch, string> build in buildList)
				{
					UnrealArch arch = build.Item1;
					string manifest = build.Item2;
					string ndkArch = GetNDKArch(arch);

					string unrealBuildPath = Path.Combine(intermediateAndroidPath, arch.ToString());
					string unrealBuildGradlePath = Path.Combine(unrealBuildPath, "gradle");

					if (!Directory.Exists(unrealBuildGradlePath))
					{
						Logger.LogInformation("Source directory missing: {GradlePath}", unrealBuildGradlePath);
						combinedBundleOK = false;
						break;
					}

					abiFilter += ", \"" + ndkArch + "\"";

					int unrealBuildGradlePathLength = unrealBuildGradlePath.Length;
					string[] sourceFiles = Directory.GetFiles(unrealBuildGradlePath, "*.*", SearchOption.AllDirectories);
					foreach (string filename in sourceFiles)
					{
						// make the dest filename with the same structure as it was in SourceDir
						string destFilename = Path.Combine(unrealGradleDest, Utils.MakePathRelativeTo(filename, unrealBuildGradlePath));

						// skip the build directories
						string workname = filename.Replace("\\", "/", StringComparison.Ordinal);
						if (workname.Contains("/.", StringComparison.Ordinal))
						{
							continue;
						}

						string directoryName = Path.GetDirectoryName(filename)!.Substring(unrealBuildGradlePathLength);
						string[] directoryNameComponents = directoryName.Split(Path.DirectorySeparatorChar, StringSplitOptions.RemoveEmptyEntries);
						int buildDirIndex = Array.IndexOf(directoryNameComponents, "build");
						// if a build directory exists
						if (buildDirIndex >= 0)
						{
							// get the directory component index where app/src/main (JavaSrcRootComponents) begins
							int javaSrcRootIndex = Array.IndexOf(directoryNameComponents, javaSrcRootComponents[0]);
							for (int c = 1; c < javaSrcRootComponents.Length && javaSrcRootIndex >= 0; ++c)
							{
								int nextComponentIndex = Array.IndexOf(directoryNameComponents, javaSrcRootComponents[c]);
								if (nextComponentIndex != javaSrcRootIndex + c)
								{
									javaSrcRootIndex = -1;
								}
							}
							// if the said build directory is not beneath the Java src root
							if (javaSrcRootIndex == -1 || buildDirIndex < javaSrcRootIndex)
							{
								continue;
							}
						}

						// if destination doesn't exist, just copy it
						if (!File.Exists(destFilename))
						{
							string destSubdir = Path.GetDirectoryName(destFilename)!;
							if (!Directory.Exists(destSubdir))
							{
								Directory.CreateDirectory(destSubdir);
							}

							// copy it
							File.Copy(filename, destFilename);

							// preserve timestamp and clear read-only flags
							FileInfo destFileInfo = new(destFilename);
							destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
							File.SetLastWriteTimeUtc(destFilename, File.GetLastWriteTimeUtc(filename));

							Logger.LogInformation("Copied file {DestFilename}.", destFilename);
							continue;
						}

						if (FilesAreIdentical(filename, destFilename))
						{
							continue;
						}

						// ignore abi.gradle, we're going to generate a new one
						if (filename.EndsWith("abi.gradle", StringComparison.Ordinal))
						{
							continue;
						}

						// ignore OBBData.java, we won't use it
						if (filename.EndsWith("OBBData.java", StringComparison.Ordinal))
						{
							continue;
						}

						// deal with AndroidManifest.xml
						if (filename.EndsWith("AndroidManifest.xml", StringComparison.Ordinal))
						{
							// only allowed to differ by versionCode
							string[] sourceManifest = File.ReadAllLines(filename);
							string[] destManifest = File.ReadAllLines(destFilename);

							if (sourceManifest.Length == destManifest.Length)
							{
								bool differs = false;
								for (int index = 0; index < sourceManifest.Length; index++)
								{
									if (sourceManifest[index] == destManifest[index])
									{
										continue;
									}

									int sourceVersionIndex = sourceManifest[index].IndexOf("android:versionCode=", StringComparison.Ordinal);
									if (sourceVersionIndex < 0)
									{
										differs = true;
										break;
									}

									int destVersionIndex = destManifest[index].IndexOf("android:versionCode=", StringComparison.Ordinal);
									if (destVersionIndex < 0)
									{
										differs = true;
										break;
									}

									int sourceVersionIndex2 = sourceManifest[index].Substring(sourceVersionIndex + 22).IndexOf('\"', StringComparison.Ordinal);
									string fixedSource = String.Concat(sourceManifest[index].AsSpan(0, sourceVersionIndex + 21), sourceManifest[index].AsSpan(sourceVersionIndex + 22 + sourceVersionIndex2));

									int destVersionIndex2 = destManifest[index].Substring(destVersionIndex + 22).IndexOf('\"', StringComparison.Ordinal);
									string fixedDest = String.Concat(sourceManifest[index].AsSpan(0, destVersionIndex + 21), destManifest[index].AsSpan(destVersionIndex + 22 + destVersionIndex2));

									if (fixedSource != fixedDest)
									{
										differs = true;
										break;
									}
								}
								if (!differs)
								{
									continue;
								}
							}

							// differed too much
							combinedBundleOK = false;
							Logger.LogInformation("AndroidManifest.xml files differ too much to combine for single AAB: '{Filename}' != '{DestFilename}'", filename, destFilename);
							break;
						}

						// deal with buildAdditions.gradle
						if (filename.EndsWith("buildAdditions.gradle", StringComparison.Ordinal))
						{
							// allow store filepath to differ
							string[] sourceProperties = File.ReadAllLines(filename);
							string[] destProperties = File.ReadAllLines(destFilename);

							if (sourceProperties.Length == destProperties.Length)
							{
								bool differs = false;
								for (int index = 0; index < sourceProperties.Length; index++)
								{
									if (sourceProperties[index] == destProperties[index])
									{
										continue;
									}

									if (sourceProperties[index].Contains("storeFile file(", StringComparison.Ordinal) && destProperties[index].Contains("storeFile file(", StringComparison.Ordinal))
									{
										continue;
									}

									differs = true;
									break;
								}
								if (!differs)
								{
									continue;
								}
							}

							// differed too much
							combinedBundleOK = false;
							Logger.LogInformation("buildAdditions.gradle files differ too much to combine for single AAB: '{Filename}' != '{DestFilename}'", filename, destFilename);
							break;
						}

						// deal with gradle.properties
						if (filename.EndsWith("gradle.properties", StringComparison.Ordinal))
						{
							// allow STORE_VERSION and OUTPUT_FILENAME to differ
							// only allowed to differ by versionCode
							string[] sourceProperties = File.ReadAllLines(filename);
							string[] destProperties = File.ReadAllLines(destFilename);

							if (sourceProperties.Length == destProperties.Length)
							{
								bool differs = false;
								for (int index = 0; index < sourceProperties.Length; index++)
								{
									if (sourceProperties[index] == destProperties[index])
									{
										continue;
									}

									if (sourceProperties[index].StartsWith("STORE_VERSION=", StringComparison.Ordinal) && destProperties[index].StartsWith("STORE_VERSION=", StringComparison.Ordinal))
									{
										continue;
									}

									if (sourceProperties[index].StartsWith("STORE_FILE=", StringComparison.Ordinal) && destProperties[index].StartsWith("STORE_FILE=", StringComparison.Ordinal))
									{
										continue;
									}

									if (sourceProperties[index].StartsWith("DEBUG_STORE_FILE=", StringComparison.Ordinal) && destProperties[index].StartsWith("DEBUG_STORE_FILE=", StringComparison.Ordinal))
									{
										continue;
									}

									if (sourceProperties[index].StartsWith("OUTPUT_FILENAME=", StringComparison.Ordinal) && destProperties[index].StartsWith("OUTPUT_FILENAME=", StringComparison.Ordinal))
									{
										continue;
									}

									if (sourceProperties[index].StartsWith("OUTPUT_BUNDLEFILENAME=", StringComparison.Ordinal) && destProperties[index].StartsWith("OUTPUT_BUNDLEFILENAME=", StringComparison.Ordinal))
									{
										continue;
									}

									if (sourceProperties[index].StartsWith("OUTPUT_UNIVERSALFILENAME=", StringComparison.Ordinal) && destProperties[index].StartsWith("OUTPUT_UNIVERSALFILENAME=", StringComparison.Ordinal))
									{
										continue;
									}

									differs = true;
									break;
								}
								if (!differs)
								{
									continue;
								}
							}

							// differed too much
							combinedBundleOK = false;
							Logger.LogInformation("gradle.properties files differ too much to combine for single AAB: '{Filename}' != '{DestFilename}'", filename, destFilename);
							break;
						}

						// there are unknown differences, cannot make a single AAB
						combinedBundleOK = false;
						Logger.LogInformation("Gradle projects differ too much to combine for single AAB: '{Filename}' != '{DestFilename}'", filename, destFilename);
						break;
					}
				}

				if (combinedBundleOK)
				{
					string ndkArch = archs[0].NativeArch;

					string unrealBuildGradlePath = unrealGradleDest;

					// write a new abi.gradle
					StringBuilder abiGradle = new();
					abiGradle.AppendLine("android {");
					abiGradle.AppendLine("\tdefaultConfig {");
					abiGradle.AppendLine("\t\tndk {");
					abiGradle.AppendLine(String.Format("\t\t\tabiFilters{0}", abiFilter.Substring(1)));
					abiGradle.AppendLine("\t\t}");
					abiGradle.AppendLine("\t}");
					abiGradle.AppendLine("}");
					string abiGradleFilename = Path.Combine(unrealGradleDest, "app", "abi.gradle");
					File.WriteAllText(abiGradleFilename, abiGradle.ToString());

					// update manifest to use versionCode properly
					string baseStoreVersion = GetStoreVersion(null).ToString();
					string manifestFilename = Path.Combine(unrealBuildGradlePath, Path.Combine(javaSrcRootComponents), "AndroidManifest.xml");
					string[] manifestContents = File.ReadAllLines(manifestFilename);
					for (int index = 0; index < manifestContents.Length; index++)
					{
						int manifestVersionIndex = manifestContents[index].IndexOf("android:versionCode=", StringComparison.Ordinal);
						if (manifestVersionIndex < 0)
						{
							continue;
						}

						int manifestVersionIndex2 = manifestContents[index].Substring(manifestVersionIndex + 22).IndexOf('\"', StringComparison.Ordinal);
						manifestContents[index] = String.Concat(manifestContents[index].AsSpan(0, manifestVersionIndex + 21), baseStoreVersion, manifestContents[index].AsSpan(manifestVersionIndex + 22 + manifestVersionIndex2));
						break;
					}
					File.WriteAllLines(manifestFilename, manifestContents);

					bool enableUniversalAPK = false;
					ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bEnableUniversalAPK", out enableUniversalAPK);

					// update gradle.properties to set STORE_VERSION properly, and OUTPUT_BUNDLEFILENAME
					string gradlePropertiesFilename = Path.Combine(unrealBuildGradlePath, "gradle.properties");
					string gradlePropertiesContent = File.ReadAllText(gradlePropertiesFilename);
					gradlePropertiesContent += String.Format("\nSTORE_VERSION={0}\nOUTPUT_BUNDLEFILENAME={1}\n", baseStoreVersion,
						Path.GetFileNameWithoutExtension(outputPath).Replace("UnrealGame", projectName, StringComparison.Ordinal) + ".aab");
					if (enableUniversalAPK)
					{
						gradlePropertiesContent += String.Format("OUTPUT_UNIVERSALFILENAME={0}\n",
							Path.GetFileNameWithoutExtension(outputPath).Replace("UnrealGame", projectName, StringComparison.Ordinal) + "_universal.apk");
					}
					File.WriteAllText(gradlePropertiesFilename, gradlePropertiesContent);

					string gradleScriptPath = Path.Combine(unrealBuildGradlePath, "gradlew");
					if (!OperatingSystem.IsWindows())
					{
						// fix permissions for Mac/Linux
						Logger.LogInformation("Fix gradlew permissions");
						File.SetUnixFileMode(gradleScriptPath, File.GetUnixFileMode(gradleScriptPath) | UnixFileMode.UserExecute | UnixFileMode.GroupExecute | UnixFileMode.OtherExecute);
					}
					else
					{
						if (CreateRunGradle(unrealBuildGradlePath))
						{
							gradleScriptPath = Path.Combine(unrealBuildGradlePath, "rungradle.bat");
						}
						else
						{
							gradleScriptPath = Path.Combine(unrealBuildGradlePath, "gradlew.bat");
						}
					}

					string gradleBuildType = forDistribution ? ":app:bundleRelease" : ":app:bundleDebug";

					// collect optional additional Gradle parameters from plugins
					string gradleOptions = _upl.ProcessPluginNode(ndkArch, "gradleParameters", gradleBuildType); //  "--stacktrace --debug " + GradleBuildType);
					string gradleSecondCallOptions = _upl.ProcessPluginNode(ndkArch, "gradleSecondCallParameters", "");

					// make sure destination exists
					//Directory.CreateDirectory(Path.GetDirectoryName(DestApkName));

					// Use gradle to build the .apk file
					string shellExecutable = OperatingSystem.IsWindows() ? "cmd.exe" : "/bin/sh";
					string shellParametersBegin = OperatingSystem.IsWindows() ? "/c " : "-c '";
					string shellParametersEnd = OperatingSystem.IsWindows() ? "" : "'";
					RunCommandLineProgramWithExceptionAndFiltering(unrealBuildGradlePath, shellExecutable, shellParametersBegin + "\"" + gradleScriptPath + "\" " + gradleOptions + shellParametersEnd, Logger, "Making .aab with Gradle...");

					if (!String.IsNullOrEmpty(gradleSecondCallOptions))
					{
						RunCommandLineProgramWithExceptionAndFiltering(unrealBuildGradlePath, shellExecutable, shellParametersBegin + "\"" + gradleScriptPath + "\" " + gradleSecondCallOptions + shellParametersEnd, Logger, "Additional Gradle steps...");
					}

					// For build machine run a clean afterward to clean up intermediate files (does not remove final APK)
					if (isBuildMachine)
					{
						//GradleOptions = "tasks --all";
						//RunCommandLineProgramWithException(UnrealBuildGradlePath, ShellExecutable, ShellParametersBegin + "\"" + GradleScriptPath + "\" " + GradleOptions + ShellParametersEnd, "Listing all tasks...");

						gradleOptions = "clean";
						RunCommandLineProgramWithExceptionAndFiltering(unrealBuildGradlePath, shellExecutable, shellParametersBegin + "\"" + gradleScriptPath + "\" " + gradleOptions + shellParametersEnd, Logger, "Cleaning Gradle intermediates...");
					}
				}
				else
				{
					// generate an AAB for each architecture separately, was unable to merge
					foreach (Tuple<UnrealArch, string> build in buildList)
					{
						UnrealArch arch = build.Item1;
						string manifest = build.Item2;
						string ndkArch = GetNDKArch(arch);

						Logger.LogInformation("\n===={Time}====GENERATING BUNDLE====={Arch}================================================================", DateTime.Now.ToString(), arch);

						string unrealBuildPath = Path.Combine(intermediateAndroidPath, arch.ToString());
						string unrealBuildGradlePath = Path.Combine(unrealBuildPath, "gradle");

						string gradleScriptPath = Path.Combine(unrealBuildGradlePath, "gradlew");
						if (!OperatingSystem.IsWindows())
						{
							// fix permissions for Mac/Linux
							Logger.LogInformation("Fix gradlew permissions");
							File.SetUnixFileMode(gradleScriptPath, File.GetUnixFileMode(gradleScriptPath) | UnixFileMode.UserExecute | UnixFileMode.GroupExecute | UnixFileMode.OtherExecute);
						}
						else
						{
							if (CreateRunGradle(unrealBuildGradlePath))
							{
								gradleScriptPath = Path.Combine(unrealBuildGradlePath, "rungradle.bat");
							}
							else
							{
								gradleScriptPath = Path.Combine(unrealBuildGradlePath, "gradlew.bat");
							}
						}

						string gradleBuildType = forDistribution ? ":app:bundleRelease" : ":app:bundleDebug";

						// collect optional additional Gradle parameters from plugins
						string gradleOptions = _upl.ProcessPluginNode(ndkArch, "gradleParameters", gradleBuildType); //  "--stacktrace --debug " + GradleBuildType);
						string gradleSecondCallOptions = _upl.ProcessPluginNode(ndkArch, "gradleSecondCallParameters", "");

						// make sure destination exists
						//Directory.CreateDirectory(Path.GetDirectoryName(DestApkName));

						// Use gradle to build the .apk file
						string shellExecutable = OperatingSystem.IsWindows() ? "cmd.exe" : "/bin/sh";
						string shellParametersBegin = OperatingSystem.IsWindows() ? "/c " : "-c '";
						string shellParametersEnd = OperatingSystem.IsWindows() ? "" : "'";
						RunCommandLineProgramWithExceptionAndFiltering(unrealBuildGradlePath, shellExecutable, shellParametersBegin + "\"" + gradleScriptPath + "\" " + gradleOptions + shellParametersEnd, Logger, "Making .aab with Gradle...");

						if (!String.IsNullOrEmpty(gradleSecondCallOptions))
						{
							RunCommandLineProgramWithExceptionAndFiltering(unrealBuildGradlePath, shellExecutable, shellParametersBegin + "\"" + gradleScriptPath + "\" " + gradleSecondCallOptions + shellParametersEnd, Logger, "Additional Gradle steps...");
						}

						// For build machine run a clean afterward to clean up intermediate files (does not remove final APK)
						if (isBuildMachine)
						{
							//GradleOptions = "tasks --all";
							//RunCommandLineProgramWithException(UnrealBuildGradlePath, ShellExecutable, ShellParametersBegin + "\"" + GradleScriptPath + "\" " + GradleOptions + ShellParametersEnd, "Listing all tasks...");

							gradleOptions = "clean";
							RunCommandLineProgramWithExceptionAndFiltering(unrealBuildGradlePath, shellExecutable, shellParametersBegin + "\"" + gradleScriptPath + "\" " + gradleOptions + shellParametersEnd, Logger, "Cleaning Gradle intermediates...");
						}
					}
				}
			}

			Logger.LogInformation("\n===={Time}====COMPLETED MAKE APK=======================================================================", DateTime.Now.ToString());
		}

		public static string GetAFSExecutable(UnrealTargetPlatform target, ILogger logger)
		{
			if (target == UnrealTargetPlatform.Win64)
			{
				return "win-x64/UnrealAndroidFileTool.exe";
			}
			if (target == UnrealTargetPlatform.Mac)
			{
				return "osx-x64/UnrealAndroidFileTool";
			}
			if (target == UnrealTargetPlatform.Linux)
			{
				return "linux-x64/UnrealAndroidFileTool";
			}
			logger.LogWarning("GetAFSExecutable unsupported target, assuming Win64");
			return "win-x64/UnrealAndroidFileTool.exe";
		}

		private List<string> CollectPluginDataPaths(TargetReceipt receipt)
		{
			List<string> pluginExtras = [];
			if (receipt == null)
			{
				Logger.LogInformation("Receipt is NULL");
				return pluginExtras;
			}

			// collect plugin extra data paths from target receipt
			IEnumerable<ReceiptProperty> results = receipt.AdditionalProperties.Where(x => x.Name == "AndroidPlugin");
			foreach (ReceiptProperty property in results)
			{
				// Keep only unique paths
				string pluginPath = property.Value;
				if (pluginExtras.FirstOrDefault(x => x == pluginPath) == null)
				{
					pluginExtras.Add(pluginPath);
					Logger.LogInformation("AndroidPlugin: {PluginPath}", pluginPath);
				}
			}
			return pluginExtras;
		}

		public override bool PrepTargetForDeployment(TargetReceipt receipt)
		{
			//Logger.LogInformation("$$$$$$$$$$$$$$ PrepTargetForDeployment $$$$$$$$$$$$$$$$$");

			DirectoryReference projectDirectory = DirectoryReference.FromFile(ProjectFile) ?? Unreal.EngineDirectory;
			string targetName = (ProjectFile == null ? receipt.TargetName : ProjectFile.GetFileNameWithoutAnyExtensions());

			AndroidToolChain toolChain = (AndroidToolChain)((AndroidPlatform)UEBuildPlatform.GetBuildPlatform(receipt.Platform)).CreateTempToolChainForProject(ProjectFile);

			// get the receipt
			SetAndroidConfigPluginDirectories(CollectConfigPluginDirectories(receipt));
			SetAndroidPluginData(receipt.Architectures, CollectPluginDataPaths(receipt));

			bool shouldCompileAsDll = receipt.HasValueForAdditionalProperty("CompileAsDll", "true");

			if (receipt.HasValueForAdditionalProperty("ForcePackageDataInsideApk", "true"))
			{
				Logger.LogInformation("Receipt property ForcePackageDataInsideApk=true: packaging data inside the APK");
				PackageDataInsideApk = true;
			}
			SavePackageInfo(targetName, projectDirectory.FullName, receipt.TargetType, shouldCompileAsDll);

			// Get the output paths
			BuildProductType productType = shouldCompileAsDll ? BuildProductType.DynamicLibrary : BuildProductType.Executable;
			List<FileReference> outputPaths = [.. receipt.BuildProducts.Where(x => x.Type == productType).Select(x => x.Path)];
			if (outputPaths.Count < 1)
			{
				throw new BuildException("Target file does not contain either executable or dynamic library .so");
			}

			// we need to strip architecture from any of the output paths
			string baseSoName = AndroidToolChain.RemoveArchName(outputPaths[0].FullName);

			// make an apk at the end of compiling, so that we can run without packaging (debugger, cook on the fly, etc)
			string relativeEnginePath = Unreal.EngineDirectory.MakeRelativeTo(DirectoryReference.GetCurrentDirectory());

			MakeApk(toolChain, targetName, receipt.TargetType, projectDirectory.FullName, baseSoName, relativeEnginePath, forDistribution: false, cookFlavor: "", configuration: receipt.Configuration,
				makeSeparateApks: ShouldMakeSeparateApks(), disallowPackagingDataInApk: false, disallowExternalFilesDir: true, skipGradleBuild: shouldCompileAsDll, isArchive: false, isFromUAT: false);

			// if we made any non-standard .apk files, the generated debugger settings may be wrong
			if (ShouldMakeSeparateApks() && (outputPaths.Count > 1 || !outputPaths[0].FullName.Contains("-armv7", StringComparison.Ordinal)))
			{
				Logger.LogInformation("================================================================================================================================");
				Logger.LogInformation("Non-default apk(s) have been made: If you are debugging, you will need to manually select one to run in the debugger properties!");
				Logger.LogInformation("================================================================================================================================");
			}
			return true;
		}

		// Store generated package name in a text file for builds that do not generate an apk file 
		public bool SavePackageInfo(string targetName, string projectDirectory, TargetType inTargetType, bool isEmbedded)
		{
			string packageName = GetPackageName(targetName);
			string destPackageNameFileName = Path.Combine(projectDirectory, "Binaries", "Android", "packageInfo.txt");

			string[] packageInfoSource =
			[
				packageName,
				GetStoreVersion(null).ToString(),
				GetVersionDisplayName(isEmbedded),
				String.Format("name='com.epicgames.unreal.GameActivity.AppType' value='{0}'", inTargetType == TargetType.Game ? "" : inTargetType.ToString()),
			];

			Logger.LogInformation("Writing packageInfo pkgName:{PkgName} storeVersion:{StoreVer} versionDisplayName:{Version} to {DestFile}", packageInfoSource[0], packageInfoSource[1], packageInfoSource[2], destPackageNameFileName);

			string destDirectory = Path.GetDirectoryName(destPackageNameFileName)!;
			if (!Directory.Exists(destDirectory))
			{
				Directory.CreateDirectory(destDirectory);
			}

			File.WriteAllLines(destPackageNameFileName, packageInfoSource);

			return true;
		}

		public static bool ShouldMakeSeparateApks()
		{
			// @todo android fat binary: Currently, there isn't much utility in merging multiple .so's into a single .apk except for debugging,
			// but we can't properly handle multiple GPU architectures in a single .apk, so we are disabling the feature for now
			// The user will need to manually select the apk to run in their Visual Studio debugger settings (see Override APK in TADP, for instance)
			// If we change this, pay attention to <OverrideAPKPath> in AndroidProjectGenerator
			return true;

			// check to see if the project wants separate apks
			// 			ConfigCacheIni Ini = nGetConfigCacheIni("Engine");
			// 			bool bSeparateApks = false;
			// 			Ini.GetBool("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "bSplitIntoSeparateApks", out bSeparateApks);
			// 
			// 			return bSeparateApks;
		}

		public bool PrepForUATPackageOrDeploy(FileReference projectFile, string projectName, DirectoryReference projectDirectory, string executablePath, string engineDirectory, bool forDistribution, string cookFlavor, UnrealTargetConfiguration configuration, bool isDataDeploy, bool disallowExternalFilesDir, bool skipGradleBuild, bool isArchive)
		{
			//Logger.LogInformation("$$$$$$$$$$$$$$ PrepForUATPackageOrDeploy $$$$$$$$$$$$$$$$$");

			TargetType type = TargetType.Game;
			if (cookFlavor.EndsWith("Client", StringComparison.Ordinal))
			{
				type = TargetType.Client;
			}
			else if (cookFlavor.EndsWith("Server", StringComparison.Ordinal))
			{
				type = TargetType.Server;
			}

			// note that we cannot allow the data packaged into the APK if we are doing something like Launch On that will not make an obb
			// file and instead pushes files directly via deploy
			AndroidTargetRules targetRules = new();
			new CommandLineArguments(Environment.GetCommandLineArgs()).ApplyTo(targetRules, Logger);
			ClangToolChainOptions options = AndroidPlatform.CreateToolChainOptions(targetRules);
			AndroidToolChain toolChain = new(projectFile, options, Logger);

			SavePackageInfo(projectName, projectDirectory.FullName, type, skipGradleBuild);

			MakeApk(toolChain, projectName, type, projectDirectory.FullName, executablePath, engineDirectory, forDistribution: forDistribution, cookFlavor: cookFlavor, configuration: configuration,
				makeSeparateApks: ShouldMakeSeparateApks(), disallowPackagingDataInApk: isDataDeploy, disallowExternalFilesDir: disallowExternalFilesDir,
				skipGradleBuild: skipGradleBuild, isArchive: isArchive, isFromUAT: true);
			return true;
		}

		public static void OutputReceivedDataEventHandler(DataReceivedEventArgs line, ILogger logger)
		{
			if ((line != null) && (line.Data != null))
			{
				logger.LogInformation("{Output}", line.Data);
			}
		}

		private static IoHash GenerateTemplatesHashCode(DirectoryReference engineDir)
		{
			DirectoryReference sourceDirectory = DirectoryReference.Combine(engineDir, "Build", "Android", "Java");

			if (!DirectoryReference.Exists(sourceDirectory))
			{
				return IoHash.Zero;
			}

			using Blake3.Hasher hasher = Blake3.Hasher.New();
			foreach (FileReference file in DirectoryReference.EnumerateFiles(sourceDirectory, "*.*", SearchOption.AllDirectories).Order())
			{
				using FileStream stream = FileReference.Open(file, FileMode.Open, FileAccess.Read);
				hasher.Update(IoHash.Compute(file.MakeRelativeTo(sourceDirectory)).ToByteArray());
				hasher.Update(IoHash.Compute(stream).ToByteArray());
			}
			return IoHash.FromBlake3(hasher);
		}

		private void UpdateGameActivity(string ndkArch, string engineDir, string unrealBuildPath, bool dontBundleLibrariesInAPK,
				bool javaPerfettoMarkers, UnrealTargetConfiguration configuration, bool hasSplashActivity)
		{
			string sourceFilename = Path.Combine(engineDir, "Build", "Android", "Java", "src", "com", "epicgames", "unreal", "GameActivity.java.template");
			string destFilename = Path.Combine(unrealBuildPath, "src", "com", "epicgames", "unreal", "GameActivity.java");

			// check for GameActivity.java.template override
			sourceFilename = _upl!.ProcessPluginNode(ndkArch, "gameActivityReplacement", sourceFilename);

			ConfigHierarchy ini = GetConfigCacheIni(ConfigHierarchyType.Engine);

			string gameActivityImportAdditionsDefault = "";
			string gameActivityClassAdditionsDefault = "";
			string loadUnrealDefault;
			string loadLibraryDefaults = "";

			string superClassDefault;
			if (!ini.GetString("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings", "GameActivitySuperClass", out superClassDefault))
			{
				superClassDefault = _upl.ProcessPluginNode(ndkArch, "gameActivitySuperClass", "");
				if (String.IsNullOrEmpty(superClassDefault))
				{
					superClassDefault = "NativeActivity";
				}
			}

			if (dontBundleLibrariesInAPK)
			{
				loadUnrealDefault = @"		System.load(GameApplication.getAppContext().getFilesDir().getAbsolutePath() + ""/libUnreal.so"");";

				gameActivityImportAdditionsDefault = @"
import dalvik.system.BaseDexClassLoader;
import java.util.Collection;
";

				gameActivityClassAdditionsDefault = @"
	@Override
	public ClassLoader getClassLoader() {
		ClassLoader baseClassLoader = super.getClassLoader();

		try {
			BaseDexClassLoader dexClassLoader = (BaseDexClassLoader) baseClassLoader;
			if (dexClassLoader.findLibrary(""Unreal"") == null) {
				Field pathListField = BaseDexClassLoader.class.getDeclaredField(""pathList"");
				pathListField.setAccessible(true);

				Object pathListObj = pathListField.get(dexClassLoader);

				Method addNativePathMethod = pathListObj.getClass().getMethod(""addNativePath"", Collection.class);

				String filesDir = getApplicationContext().getFilesDir().getAbsolutePath();
				Log.verbose(""Adding '"" + filesDir + ""' to GameActivity BaseDexClassLoader"");
				Collection<String> paths = Arrays.asList(filesDir);
				addNativePathMethod.invoke(pathListObj, paths);
			}
		} catch (Exception e) {
			Log.warn(""Failed to add native library path due to "" + e);
		}

		return baseClassLoader;
	}
";
			}
			else
			{
				loadUnrealDefault = @"		System.loadLibrary(""Unreal"");";
			}

			if (javaPerfettoMarkers)
			{
				gameActivityImportAdditionsDefault += "import androidx.tracing.Trace;\n";
			}

			Dictionary<string, string> replacements = new() {
				{ "//$${gameActivityMemStatAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityMemStatAdditions", "")},
				{ "//$${gameActivityImportAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityImportAdditions", gameActivityImportAdditionsDefault)},
				{ "//$${gameActivityPostImportAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityPostImportAdditions", "")},
				{ "//$${gameActivityImplementsAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityImplementsAdditions", "")},
				{ "//$${gameActivityClassAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityClassAdditions", gameActivityClassAdditionsDefault)},
				{ "//$${gameActivityReadMetadataAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityReadMetadataAdditions", "")},
				{ "//$${gameActivityOnCreateBeforeProcessSystemInfoAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnCreateBeforeProcessSystemInfoAdditions", "")},
				{ "//$${gameActivityProcessSystemInfoThreadBeforeConfigRulesAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityProcessSystemInfoThreadBeforeConfigRulesAdditions", "")},
				{ "//$${gameActivityProcessSystemInfoThreadAfterConfigRulesAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityProcessSystemInfoThreadAfterConfigRulesAdditions", "")},
				{ "//$${gameActivityOnCreateBeforeLoadLibrariesAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnCreateBeforeLoadLibrariesAdditions", "")},
				{ "//$${gameActivityOnCreateBeginningAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnCreateBeginningAdditions", "")},
				{ "//$${gameActivityOnCreateAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnCreateAdditions", "")},
				{ "//$${gameActivityOnCreateFinalAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnCreateFinalAdditions", "")},
				{ "//$${gameActivityOverrideAPKOBBPackaging}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOverrideAPKOBBPackaging", "")},
				{ "//$${gameActivityOnDestroyAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnDestroyAdditions", "")},
				{ "//$${gameActivityonConfigurationChangedAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityonConfigurationChangedAdditions", "")},
				{ "//$${gameActivityOnStartAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnStartAdditions", "")},
				{ "//$${gameActivityOnStopAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnStopAdditions", "")},
				{ "//$${gameActivityOnRestartAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnRestartAdditions", "")},
				{ "//$${gameActivityOnSaveInstanceStateAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnSaveInstanceStateAdditions", "")},
				{ "//$${gameActivityOnRequestPermissionsResultAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnRequestPermissionsResultAdditions", "")},
				{ "//$${gameActivityOnPauseAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnPauseAdditions", "")},
				{ "//$${gameActivityOnResumeAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnResumeAdditions", "")},
				{ "//$${gameActivityOnTopResumeActivityAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnTopResumeActivityAdditions", "")},
				{ "//$${gameActivityOnNewIntentAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnNewIntentAdditions", "")},
  				{ "//$${gameActivityOnActivityResultAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnActivityResultAdditions", "")},
  				{ "//$${gameActivityPreConfigRulesParseAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityPreConfigRulesParseAdditions", "")},
  				{ "//$${gameActivityPostConfigRulesAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityPostConfigRulesAdditions", "")},
  				{ "//$${gameActivityFinalizeConfigRulesAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityFinalizeConfigRulesAdditions", "")},
				{ "//$${gameActivityBeforeConfigRulesAppliedAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityBeforeConfigRulesAppliedAdditions", "")},
				{ "//$${gameActivityAfterMainViewCreatedAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityAfterMainViewCreatedAdditions", "")},
				{ "//$${gameActivityResizeKeyboardAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityResizeKeyboardAdditions", "")},
				{ "//$${gameActivityLoggerCallbackAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityLoggerCallbackAdditions", "")},
				{ "//$${gameActivityGetCommandLineAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityGetCommandLineAdditions", "")},
				{ "//$${gameActivityGetLoginIdAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityGetLoginIdAdditions", "")},
				{ "//$${gameActivityGetFunnelIdAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityGetFunnelIdAdditions", "")},
				{ "//$${gameActivityAllowedRemoteNotificationsAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityAllowedRemoteNotificationsAdditions", "")},
				{ "//$${gameActivityAndroidThunkJavaIapBeginPurchase}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityAndroidThunkJavaIapBeginPurchase", "")},
				{ "//$${gameActivityIapSetupServiceAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityIapSetupServiceAdditions", "")},
				{ "//$${gameActivityOnRestartApplicationAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityOnRestartApplicationAdditions", "")},
				{ "//$${gameActivityForceQuitAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityForceQuitAdditions", "")},
				{ "//$${gameActivitySetCrashContextData}$$", _upl.ProcessPluginNode(ndkArch, "gameActivitySetCrashContextData", "")},
				{ "//$${gameActivityConsoleCategoryAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameActivityConsoleCategoryAdditions", "")},
				{ "//$${soLoadUnreal}$$", _upl.ProcessPluginNode(ndkArch, "soLoadUnreal", loadUnrealDefault)},
				{ "//$${soLoadLibrary}$$", _upl.ProcessPluginNode(ndkArch, "soLoadLibrary", loadLibraryDefaults)},
				{ "$${gameActivitySuperClass}$$", superClassDefault},
				{ "$${gameActivityIsShippingConfig}$$", configuration == UnrealTargetConfiguration.Shipping ? "true" : "false"},
				{ "$${gameActivityHasSplashActivity}$$", hasSplashActivity ? "true" : "false"},
			};

			string[] templateSrc = File.ReadAllLines(sourceFilename);
			string[]? templateDest = File.Exists(destFilename) ? File.ReadAllLines(destFilename) : null;

			bool templateChanged = false;
			for (int lineIndex = 0; lineIndex < templateSrc.Length; ++lineIndex)
			{
				string srcLine = templateSrc[lineIndex];
				bool changed = false;

				if (!javaPerfettoMarkers)
				{
					if (srcLine.StartsWith("Trace.", StringComparison.Ordinal))
					{
						templateSrc[lineIndex] = "";
						changed = true;
						templateChanged = true;
					}
				}

				if (!changed)
				{
					foreach (KeyValuePair<string, string> kvp in replacements)
					{
						if (srcLine.Contains(kvp.Key, StringComparison.Ordinal))
						{
							if (javaPerfettoMarkers)
							{
								srcLine = srcLine.Replace(kvp.Key, kvp.Value, StringComparison.Ordinal);
							}
							else
							{
								int traceStartIndex = kvp.Value.IndexOf("Trace.", StringComparison.Ordinal);
								if (traceStartIndex == 0 || (traceStartIndex > 0 && kvp.Value[traceStartIndex - 1] == '\n'))
								{
									string addition = kvp.Value;
									do
									{
										int traceEndIndex = addition.IndexOf('\n', traceStartIndex);
										if (traceEndIndex < 0)
										{
											addition = addition.Substring(0, traceStartIndex);
										}
										else
										{
											addition = String.Concat(addition.AsSpan(0, traceStartIndex), addition.AsSpan(traceEndIndex + 1));
										}
										traceStartIndex = addition.IndexOf("Trace.", traceStartIndex, StringComparison.Ordinal);
									} while (traceStartIndex >= 0);
									srcLine = srcLine.Replace(kvp.Key, addition, StringComparison.Ordinal);
								}
								else
								{
									srcLine = srcLine.Replace(kvp.Key, kvp.Value, StringComparison.Ordinal);
								}
							}
							changed = true;
						}
					}
					if (changed)
					{
						templateSrc[lineIndex] = srcLine;
						templateChanged = true;
					}
				}
			}

			if (templateChanged)
			{
				// deal with insertions of newlines
				templateSrc = String.Join("\n", templateSrc).Split(["\r\n", "\r", "\n"], StringSplitOptions.None);
			}

			if (templateDest == null || templateSrc.Length != templateDest.Length || !templateSrc.SequenceEqual(templateDest))
			{
				Logger.LogInformation("");
				Logger.LogInformation("==== Writing new GameActivity.java file to {DestFile} ====", destFilename);
				File.WriteAllLines(destFilename, templateSrc);
			}
		}

		private void UpdateGameApplication(string ndkArch, string engineDir, string unrealBuildPath,
				bool javaPerfettoMarkers, UnrealTargetConfiguration configuration, string soName)
		{
			string sourceFilename = Path.Combine(engineDir, "Build", "Android", "Java", "src", "com", "epicgames", "unreal", "GameApplication.java.template");
			string destFilename = Path.Combine(unrealBuildPath, "src", "com", "epicgames", "unreal", "GameApplication.java");

			string gameApplicationImportAdditionsDefault = "";
			if (javaPerfettoMarkers)
			{
				gameApplicationImportAdditionsDefault += "import androidx.tracing.Trace;\n";
			}

			// add dependencies to early load during SplashActivity (optional)
			List<string> unrealDependencies = GetSODependencies(soName);
			string gameApplicationEarlyLoad = "";
			if (unrealDependencies.Count > 0)
			{
				// Make sure these are first then release the lock
				unrealDependencies.Remove("GLESv3");
				unrealDependencies.Remove("EGL");
				gameApplicationEarlyLoad += $"Trace.beginSection(\"GLESv3\");\n\t\t\tSystem.loadLibrary(\"GLESv3\");\nTrace.endSection();\n";
				gameApplicationEarlyLoad += $"Trace.beginSection(\"EGL\");\n\t\t\tSystem.loadLibrary(\"EGL\");\nTrace.endSection();\n";
				gameApplicationEarlyLoad += $"\t\t\tProcessSystemInfoLock.unlock();\n";

				foreach (string sharedLibrary in unrealDependencies)
				{
					gameApplicationEarlyLoad += $"Trace.beginSection(\"{sharedLibrary}\");\n\t\t\tSystem.loadLibrary(\"{sharedLibrary}\");\nTrace.endSection();\n";
				}
			}

			Dictionary<string, string> replacements = new() {
				{ "//$${gameApplicationImportAdditions}$$", _upl!.ProcessPluginNode(ndkArch, "gameApplicationImportAdditions", gameApplicationImportAdditionsDefault)},
				{ "//$${gameApplicationImplementsAdditions}$$", _upl!.ProcessPluginNode(ndkArch, "gameApplicationImplementsAdditions", "")},
				{ "//$${gameApplicationOnCreateAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameApplicationOnCreateAdditions", "")},
				{ "//$${gameApplicationOnCreateAdditionsAlways}$$", _upl.ProcessPluginNode(ndkArch, "gameApplicationOnCreateAdditionsAlways", "")},
				{ "//$${gameApplicationAttachBaseContextAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameApplicationAttachBaseContextAdditions", "")},
				{ "//$${gameApplicationOnLowMemoryAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameApplicationOnLowMemoryAdditions", "")},
				{ "//$${gameApplicationOnTrimMemoryAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameApplicationOnTrimMemoryAdditions", "")},
				{ "//$${gameApplicationOnConfigurationChangedAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameApplicationOnConfigurationChangedAdditions", "")},
				{ "//$${gameApplicationClassAdditions}$$", _upl.ProcessPluginNode(ndkArch, "gameApplicationClassAdditions", "")},
				{ "$${gameApplicationIsShippingConfig}$$", configuration == UnrealTargetConfiguration.Shipping ? "true" : "false"},
				{ "//$${gameApplicationEarlyLoadAdditions}$$", gameApplicationEarlyLoad},
			};

			string[] templateSrc = File.ReadAllLines(sourceFilename);
			string[]? templateDest = File.Exists(destFilename) ? File.ReadAllLines(destFilename) : null;

			bool templateChanged = false;
			for (int lineIndex = 0; lineIndex < templateSrc.Length; ++lineIndex)
			{
				string srcLine = templateSrc[lineIndex];
				bool changed = false;

				if (!javaPerfettoMarkers)
				{
					if (srcLine.StartsWith("Trace.", StringComparison.Ordinal))
					{
						templateSrc[lineIndex] = "";
						changed = true;
						templateChanged = true;
					}
				}

				if (!changed)
				{
					foreach (KeyValuePair<string, string> kvp in replacements)
					{
						if (srcLine.Contains(kvp.Key, StringComparison.Ordinal))
						{
							if (javaPerfettoMarkers)
							{
								srcLine = srcLine.Replace(kvp.Key, kvp.Value, StringComparison.Ordinal);
							}
							else
							{
								int traceStartIndex = kvp.Value.IndexOf("Trace.", StringComparison.Ordinal);
								if (traceStartIndex == 0 || (traceStartIndex > 0 && kvp.Value[traceStartIndex - 1] == '\n'))
								{
									string addition = kvp.Value;
									do
									{
										int traceEndIndex = addition.IndexOf('\n', traceStartIndex);
										if (traceEndIndex < 0)
										{
											addition = addition.Substring(0, traceStartIndex);
										}
										else
										{
											addition = String.Concat(addition.AsSpan(0, traceStartIndex), addition.AsSpan(traceEndIndex + 1));
										}
										traceStartIndex = addition.IndexOf("Trace.", traceStartIndex, StringComparison.Ordinal);
									} while (traceStartIndex >= 0);
									srcLine = srcLine.Replace(kvp.Key, addition, StringComparison.Ordinal);
								}
								else
								{
									srcLine = srcLine.Replace(kvp.Key, kvp.Value, StringComparison.Ordinal);
								}
							}
							changed = true;
						}
					}
					if (changed)
					{
						templateSrc[lineIndex] = srcLine;
						templateChanged = true;
					}
				}
			}

			if (templateChanged)
			{
				// deal with insertions of newlines
				templateSrc = String.Join("\n", templateSrc).Split(["\r\n", "\r", "\n"], StringSplitOptions.None);
			}

			if (templateDest == null || templateSrc.Length != templateDest.Length || !templateSrc.SequenceEqual(templateDest))
			{
				Logger.LogInformation("");
				Logger.LogInformation("==== Writing new GameApplication.java file to {DestFile} ====", destFilename);
				File.WriteAllLines(destFilename, templateSrc);
			}
		}

		private void CreateAdditonalBuildPathFiles(string ndkArch, string unrealBuildPath, XDocument filesToAdd)
		{
			Dictionary<string, string?> pathsAndRootEls = [];

			foreach (XElement element in filesToAdd.Root!.Elements())
			{
				string relPath = element.Value;
				if (relPath != null)
				{
					XAttribute? typeAttr = element.Attribute("rootEl");
					pathsAndRootEls[relPath] = typeAttr?.Value;
				}
			}

			foreach (KeyValuePair<string, string?> entry in pathsAndRootEls)
			{
				string uplNodeName = entry.Key.Replace("/", "__", StringComparison.Ordinal).Replace(".", "__", StringComparison.Ordinal);
				string content;
				if (entry.Value == null)
				{
					// no root element, assume not XML
					content = _upl!.ProcessPluginNode(ndkArch, uplNodeName, "");
				}
				else
				{
					XDocument contentDoc = new(new XElement(entry.Value));
					_upl!.ProcessPluginNode(ndkArch, uplNodeName, "", ref contentDoc);
					content = XML_HEADER + "\n" + contentDoc.ToString();
				}

				string destPath = Path.Combine(unrealBuildPath, entry.Key);
				if (!File.Exists(destPath) || File.ReadAllText(destPath) != content)
				{
					File.WriteAllText(destPath, content);
				}
			}
		}

		private AndroidAARHandler CreateAARHandler(string engineDir, string unrealBuildPath, IEnumerable<string> ndkArches, bool handleDependencies = true)
		{
			AndroidAARHandler aarHandler = new();
			string importList = "";

			// Get some common paths
			string androidHome = Environment.ExpandEnvironmentVariables("%ANDROID_HOME%").TrimEnd('/', '\\');
			engineDir = engineDir.TrimEnd('/', '\\');

			// Add the AARs from the default aar-imports.txt
			// format: Package,Name,Version
			string importsFile = Path.Combine(unrealBuildPath, "aar-imports.txt");
			if (File.Exists(importsFile))
			{
				importList = File.ReadAllText(importsFile);
			}

			// Run the UPL imports section for each architecture and add any new imports (duplicates will be removed)
			foreach (string ndkArch in ndkArches)
			{
				importList = _upl!.ProcessPluginNode(ndkArch, "AARImports", importList);
			}

			// Add the final list of imports and get dependencies
			foreach (string line in importList.Split('\n'))
			{
				string trimmed = line.Trim(' ', '\r');

				if (trimmed.StartsWith("repository ", StringComparison.Ordinal))
				{
					string directoryPath = trimmed.Substring(11).Trim(' ').TrimEnd('/', '\\');
					directoryPath = directoryPath.Replace("$(ENGINEDIR)", engineDir, StringComparison.Ordinal);
					directoryPath = directoryPath.Replace("$(ANDROID_HOME)", androidHome, StringComparison.Ordinal);
					directoryPath = directoryPath.Replace('\\', Path.DirectorySeparatorChar).Replace('/', Path.DirectorySeparatorChar);
					aarHandler.AddRepository(directoryPath, Logger);
				}
				else if (trimmed.StartsWith("repositories ", StringComparison.Ordinal))
				{
					string directoryPath = trimmed.Substring(13).Trim(' ').TrimEnd('/', '\\');
					directoryPath = directoryPath.Replace("$(ENGINEDIR)", engineDir, StringComparison.Ordinal);
					directoryPath = directoryPath.Replace("$(ANDROID_HOME)", androidHome, StringComparison.Ordinal);
					directoryPath = directoryPath.Replace('\\', Path.DirectorySeparatorChar).Replace('/', Path.DirectorySeparatorChar);
					aarHandler.AddRepositories(directoryPath, "m2repository", Logger);
				}
				else
				{
					string[] sections = trimmed.Split(',');
					if (sections.Length == 3)
					{
						string packageName = sections[0].Trim(' ');
						string baseName = sections[1].Trim(' ');
						string version = sections[2].Trim(' ');
						Logger.LogInformation("AARImports: {PackageName}, {BaseName}, {Version}", packageName, baseName, version);
						aarHandler.AddNewAAR(packageName, baseName, version, Logger, handleDependencies);
					}
				}
			}

			return aarHandler;
		}

		private void PrepareJavaLibsForGradle(string javaLibsDir, string unrealBuildGradlePath, string inMinSdkVersion, string inTargetSdkVersion, string ndkArch)
		{
			StringBuilder settingsGradleContent = new();
			StringBuilder projectDependencyContent = new();

			settingsGradleContent.AppendLine("rootProject.name='app'");
			settingsGradleContent.AppendLine("include ':app'");
			projectDependencyContent.AppendLine("dependencies {");

			string[] libDirs = Directory.GetDirectories(javaLibsDir);
			foreach (string libDir in libDirs)
			{
				string relativePath = Path.GetFileName(libDir);

				settingsGradleContent.AppendLine(String.Format("include ':{0}'", relativePath));
				projectDependencyContent.AppendLine(String.Format("\timplementation project(':{0}')", relativePath));

				string gradleProjectPath = Path.Combine(unrealBuildGradlePath, relativePath);
				string gradleProjectMainPath = Path.Combine(gradleProjectPath, "src", "main");

				string manifestFilename = Path.Combine(libDir, "AndroidManifest.xml");
				string gradleManifest = Path.Combine(gradleProjectMainPath, "AndroidManifest.xml");
				MakeDirectoryIfRequired(gradleManifest);

				// Copy parts were they need to be
				CleanCopyDirectory(Path.Combine(libDir, "assets"), Path.Combine(gradleProjectPath, "assets"));
				CleanCopyDirectory(Path.Combine(libDir, "libs"), Path.Combine(gradleProjectPath, "libs"));
				CleanCopyDirectory(Path.Combine(libDir, "res"), Path.Combine(gradleProjectMainPath, "res"));

				// If our lib already has a src/main/java folder, don't put things into a java folder
				string srcDirectory = Path.Combine(libDir, "src", "main");
				if (Directory.Exists(Path.Combine(srcDirectory, "java")))
				{
					CleanCopyDirectory(srcDirectory, gradleProjectMainPath);
				}
				else
				{
					CleanCopyDirectory(Path.Combine(libDir, "src"), Path.Combine(gradleProjectMainPath, "java"));
				}

				// Now generate a build.gradle from the manifest
				StringBuilder buildGradleContent = new();
				buildGradleContent.AppendLine("apply plugin: 'com.android.library'");
				buildGradleContent.AppendLine("android {");
				buildGradleContent.AppendLine("\tndkVersion NDK_VERSION");
				buildGradleContent.AppendLine("\tndkPath NDK_PATH");
				buildGradleContent.AppendLine("\tcompileSdk COMPILE_SDK_VERSION.toInteger()");
				buildGradleContent.AppendLine("\tbuildToolsVersion BUILD_TOOLS_VERSION");
				buildGradleContent.AppendLine("\tcompileOptions {");
				buildGradleContent.AppendLine("\t\tsourceCompatibility JavaVersion.VERSION_17");
				buildGradleContent.AppendLine("\t\ttargetCompatibility JavaVersion.VERSION_17");
				buildGradleContent.AppendLine("\t\tcoreLibraryDesugaringEnabled true");
				buildGradleContent.AppendLine("\t}");
				buildGradleContent.AppendLine("\tdefaultConfig {");
				buildGradleContent.AppendLine("\t\tmultiDexEnabled true");

				// Try to get the SDK target from the AndroidManifest.xml
				string versionCode = "";
				string versionName = "";
				string minSdkVersion = inMinSdkVersion;
				string targetSdkVersion = inTargetSdkVersion;
				XDocument manifestXML;
				if (File.Exists(manifestFilename))
				{
					try
					{
						manifestXML = XDocument.Load(manifestFilename);

						XAttribute? versionCodeAttr = manifestXML.Root!.Attribute(XName.Get("versionCode", "http://schemas.android.com/apk/res/android"));
						if (versionCodeAttr != null)
						{
							versionCode = versionCodeAttr.Value;
						}

						XAttribute? versionNameAttr = manifestXML.Root.Attribute(XName.Get("versionName", "http://schemas.android.com/apk/res/android"));
						if (versionNameAttr != null)
						{
							versionName = versionNameAttr.Value;
						}

						XElement? useSDKNode = null;
						foreach (XElement workNode in manifestXML.Elements().First().Descendants("uses-sdk"))
						{
							useSDKNode = workNode;

							XAttribute? minSdkVersionAttr = workNode.Attribute(XName.Get("minSdkVersion", "http://schemas.android.com/apk/res/android"));
							if (minSdkVersionAttr != null)
							{
								minSdkVersion = minSdkVersionAttr.Value;
							}

							XAttribute? targetSdkVersionAttr = workNode.Attribute(XName.Get("targetSdkVersion", "http://schemas.android.com/apk/res/android"));
							if (targetSdkVersionAttr != null)
							{
								targetSdkVersion = targetSdkVersionAttr.Value;
							}
						}

						useSDKNode?.Remove();

						// rewrite the manifest if different
						string newManifestText = manifestXML.ToString();
						string oldManifestText = "";
						if (File.Exists(gradleManifest))
						{
							oldManifestText = File.ReadAllText(gradleManifest);
						}
						if (newManifestText != oldManifestText)
						{
							File.WriteAllText(gradleManifest, newManifestText);
						}
					}
					catch (Exception e)
					{
						Logger.LogError(e, "AAR Manifest file {FileName} parsing error! {Ex}", manifestFilename, e);
					}
				}

				if (!String.IsNullOrEmpty(versionCode))
				{
					buildGradleContent.AppendLine(String.Format("\t\tversionCode {0}", versionCode));
				}
				if (!String.IsNullOrEmpty(versionName))
				{
					buildGradleContent.AppendLine(String.Format("\t\tversionName \"{0}\"", versionName));
				}
				if (!String.IsNullOrEmpty(minSdkVersion))
				{
					buildGradleContent.AppendLine(String.Format("\t\tminSdkVersion {0}", minSdkVersion));
				}
				if (!String.IsNullOrEmpty(targetSdkVersion))
				{
					buildGradleContent.AppendLine(String.Format("\t\ttargetSdkVersion {0}", targetSdkVersion));
				}
				buildGradleContent.AppendLine("\t}");
				buildGradleContent.AppendLine("}");
				buildGradleContent.AppendLine("dependencies.coreLibraryDesugaring \"com.android.tools:desugar_jdk_libs:2.1.5\"");

				string additionsGradleFilename = Path.Combine(libDir, "additions.gradle");
				if (File.Exists(additionsGradleFilename))
				{
					string[] additionsLines = File.ReadAllLines(additionsGradleFilename);
					foreach (string lineContents in additionsLines)
					{
						buildGradleContent.AppendLine(lineContents);
					}
				}

				// rewrite the build.gradle if different
				string buildGradleFilename = Path.Combine(gradleProjectPath, "build.gradle");
				string newBuildGradleText = buildGradleContent.ToString();
				string oldBuildGradleText = "";
				if (File.Exists(buildGradleFilename))
				{
					oldBuildGradleText = File.ReadAllText(buildGradleFilename);
				}
				if (newBuildGradleText != oldBuildGradleText)
				{
					File.WriteAllText(buildGradleFilename, newBuildGradleText);
				}
			}
			projectDependencyContent.AppendLine("}");

			// Add any UPL settingsGradleAdditions
			settingsGradleContent.Append(_upl!.ProcessPluginNode(ndkArch, "settingsGradleAdditions", ""));

			string settingsGradleFilename = Path.Combine(unrealBuildGradlePath, "settings.gradle");
			File.WriteAllText(settingsGradleFilename, settingsGradleContent.ToString());

			string projectsGradleFilename = Path.Combine(unrealBuildGradlePath, "app", "projects.gradle");
			File.WriteAllText(projectsGradleFilename, projectDependencyContent.ToString());
		}

		private void GenerateGradleAARImports(string engineDir, string unrealBuildPath, IEnumerable<string> ndkArches)
		{
			AndroidAARHandler aarHandler = CreateAARHandler(engineDir, unrealBuildPath, ndkArches, false);
			StringBuilder aarImportsContent = new();

			// Add repositories
			aarImportsContent.AppendLine("repositories {");
			foreach (string repository in aarHandler.Repositories!)
			{
				string repositoryPath = Path.GetFullPath(repository).Replace('\\', '/');
				aarImportsContent.AppendLine("\tmaven { url uri('" + repositoryPath + "') }");
			}
			aarImportsContent.AppendLine("}");

			// Add dependencies
			aarImportsContent.AppendLine("dependencies {");
			foreach (AndroidAARHandler.AndroidAAREntry dependency in aarHandler.AARList!)
			{
				aarImportsContent.AppendLine(String.Format("\timplementation '{0}:{1}:{2}'", dependency.Filename, dependency.BaseName, dependency.Version));
			}
			aarImportsContent.AppendLine("}");

			string aarImportsFilename = Path.Combine(unrealBuildPath, "gradle", "app", "aar-imports.gradle");
			File.WriteAllText(aarImportsFilename, aarImportsContent.ToString());
		}
	}
}
