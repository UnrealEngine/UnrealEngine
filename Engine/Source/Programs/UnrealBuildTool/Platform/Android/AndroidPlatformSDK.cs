// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	internal partial class AndroidPlatformSDK : UEBuildPlatformSDK
	{
		public AndroidPlatformSDK(ILogger logger)
			: base(logger)
		{
		}

		private static void CheckEnvironmentVariables(bool useConfig, ILogger logger)
		{
			Dictionary<string, string> envVarNames = new() {
													 {"ANDROID_HOME", "SDKPath"},
													 {"NDKROOT", "NDKPath"},
													 {"JAVA_HOME", "JavaPath"}
													 };
			Dictionary<string, string> androidEnv = [];

			// first check for configuration overrides
			if (useConfig)
			{
				ConfigHierarchy configCacheIni = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, null, BuildHostPlatform.Current.Platform);
				string path;
				foreach (KeyValuePair<string, string> kvp in envVarNames)
				{
					if (GetPath(configCacheIni, "/Script/AndroidPlatformEditor.AndroidSDKSettings", kvp.Value, out path) && !String.IsNullOrEmpty(path))
					{
						androidEnv.Add(kvp.Key, path);
					}
				}
			}

			// fill in from environment variables not already set
			foreach (KeyValuePair<string, string> kvp in envVarNames)
			{
				if (!androidEnv.ContainsKey(kvp.Key))
				{
					string? envValue = Environment.GetEnvironmentVariable(kvp.Key);
					if (!String.IsNullOrEmpty(envValue))
					{
						androidEnv.Add(kvp.Key, envValue);
					}
				}
			}
				
			// If we are not running on Windows, and we are still missing a key then go and find it from alternate source
			if (!OperatingSystem.IsWindows() && !envVarNames.All(s => androidEnv.ContainsKey(s.Key)))
			{
				string userProfileDir = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
				string bashProfilePath;
				if (!OperatingSystem.IsMacOS())
				{
					bashProfilePath = Path.Combine(userProfileDir, ".bashrc");
				}
				else
				{
					bashProfilePath = Path.Combine(userProfileDir, ".zshrc");
					if (!File.Exists(bashProfilePath))
					{
						// Fallbacks
						bashProfilePath = Path.Combine(userProfileDir, ".bashrc");
						if (!File.Exists(bashProfilePath))
						{
							bashProfilePath = Path.Combine(userProfileDir, ".bash_profile");
							logger.LogWarning(".zshrc is missing. Falling back to .bash_profile.");
						}
						else
						{
							logger.LogWarning(".zshrc is missing. Falling back to .bashrc.");
						}
					}
				}
				if (File.Exists(bashProfilePath))
				{
					string[] bashProfileContents = File.ReadAllLines(bashProfilePath);

					// Walk backwards so we keep the last export setting instead of the first
					for (int lineIndex = bashProfileContents.Length - 1; lineIndex >= 0; --lineIndex)
					{
						foreach (KeyValuePair<string, string> kvp in envVarNames)
						{
							if (androidEnv.ContainsKey(kvp.Key))
							{
								continue;
							}

							if (bashProfileContents[lineIndex].StartsWith("export " + kvp.Key + "=", StringComparison.Ordinal))
							{
								string pathVar = bashProfileContents[lineIndex].Split('=')[1].Replace("\"", "", StringComparison.Ordinal);
								androidEnv.Add(kvp.Key, pathVar);
							}
						}
					}
				}
			}

			// Set for the process
			foreach (KeyValuePair<string, string> kvp in androidEnv)
			{
				Environment.SetEnvironmentVariable(kvp.Key, kvp.Value);
			}
		}

		public static string? GetNDKRoot(ILogger logger)
		{
			string? ndkPath = Environment.GetEnvironmentVariable("NDKROOT");

			// don't register if we don't have an NDKROOT specified
			if (!String.IsNullOrEmpty(ndkPath))
			{
				return ndkPath.Replace("\"", "", StringComparison.Ordinal);
			}

			// set environment variables (don't check config)
			CheckEnvironmentVariables(false, logger);

			// try NDKROOT again
			ndkPath = Environment.GetEnvironmentVariable("NDKROOT");
			if (!String.IsNullOrEmpty(ndkPath))
			{
				return ndkPath.Replace("\"", "", StringComparison.Ordinal);
			}
			return null;
		}

		protected override string? GetInstalledSDKVersion()
		{
			string? ndkPath = GetNDKRoot(Logger);

			// don't register if we don't have an NDKROOT specified
			if (String.IsNullOrEmpty(ndkPath))
			{
				return null;
			}

			return GetNdkNameFromDirectory(ndkPath);
		}

		static string? GetNdkNameFromDirectory(string directory)
		{
			// figure out the NDK version
			string? ndkToolchainVersion = null;
			string sourcePropFilename = Path.Combine(directory, "source.properties");
			if (File.Exists(sourcePropFilename))
			{
				string revisionString = "";
				string[] propertyContents = File.ReadAllLines(sourcePropFilename);
				foreach (string propertyLine in propertyContents)
				{
					if (propertyLine.StartsWith("Pkg.Revision", StringComparison.Ordinal))
					{
						revisionString = propertyLine;
						break;
					}
				}

				int equalsIndex = revisionString.IndexOf('=', StringComparison.Ordinal);
				if (equalsIndex > 0)
				{
					string[] revisionParts = revisionString.Substring(equalsIndex + 1).Trim().Split('.');
					int revisionMinor = Int32.Parse(revisionParts.Length > 1 ? revisionParts[1] : "0");
					char revisionLetter = Convert.ToChar('a' + revisionMinor);
					ndkToolchainVersion = "r" + revisionParts[0] + (revisionMinor > 0 ? Char.ToString(revisionLetter) : "");
				}
			}
			else
			{
				string releaseFilename = Path.Combine(directory, "RELEASE.TXT");
				if (File.Exists(releaseFilename))
				{
					string[] propertyContents = File.ReadAllLines(sourcePropFilename);
					ndkToolchainVersion = propertyContents[0];
				}
			}

			// return something like r10e, or null if anything went wrong above
			return ndkToolchainVersion;
		}

		static string GetStudioDir()
		{
			if (OperatingSystem.IsLinux())
			{
				return Path.Combine(Environment.GetEnvironmentVariable("HOME")!, "android-studio");
			}
			else if (OperatingSystem.IsMacOS())
			{
				string directory = Path.Combine(Environment.GetEnvironmentVariable("HOME")!, "Applications/Android Studio.app/Contents");
				return System.IO.Directory.Exists(directory) ? directory : "/Applications/Android Studio.app/Contents";
			}
			else
			{
				Debug.Assert(OperatingSystem.IsWindows());

				string? directory = Microsoft.Win32.Registry.GetValue(@"HKEY_LOCAL_MACHINE\SOFTWARE\Android Studio", "Path", null) as string;
				return !String.IsNullOrEmpty(directory) ? directory : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), @"Programs\Android Studio");
			}
		}
		
		static string GetStudioSdkDir()
		{
			if (OperatingSystem.IsLinux())
			{
				return Path.Combine(Environment.GetEnvironmentVariable("HOME")!, "Android/Sdk");
			}
			else if (OperatingSystem.IsMacOS())
			{
				return Path.Combine(Environment.GetEnvironmentVariable("HOME")!, "Library/Android/sdk");
			}
			else
			{
				Debug.Assert(OperatingSystem.IsWindows());

				string? directory = Microsoft.Win32.Registry.GetValue(@"HKEY_LOCAL_MACHINE\SOFTWARE\Android Studio", "SdkPath", null) as string;
				return !String.IsNullOrEmpty(directory) ? directory : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), @"Android\Sdk");
			}
		}

		public override string[] GetAllInstalledSDKVersions()
		{
			string studioSdkDir = GetStudioSdkDir();
			
			if (Directory.Exists(Path.Combine(studioSdkDir, "platforms", GetPlatformSpecificVersion("platforms"))))
			{
				string ndkPath = Path.Combine(studioSdkDir, "ndk");
				if (Directory.Exists(ndkPath))
				{
					return Directory.EnumerateDirectories(ndkPath).Select(GetNdkNameFromDirectory).Where(directory => directory != null).Distinct().ToArray()!;
				}
			}
			
			return [];
		}

		protected override bool TryGetEnvironmentForManualSDK(string selectedSDKVersion, out Dictionary<string, string>? envVarValues, out List<string>? pathAdds, out List<string>? pathRemoves)
		{
			pathAdds = null;
			pathRemoves = null;
			
			string? currentSdkDir = Environment.GetEnvironmentVariable("ANDROID_HOME");
			
			if (String.IsNullOrEmpty(currentSdkDir) || !Directory.Exists(Path.Combine(currentSdkDir, "platforms", GetPlatformSpecificVersion("platforms"))) || GetInstalledSDKVersion() != selectedSDKVersion)
			{
				try
				{
					string studioSdkDir = GetStudioSdkDir();
					string ndkDir = Directory.EnumerateDirectories(Path.Combine(studioSdkDir, "ndk")).First(directory => GetNdkNameFromDirectory(directory) == selectedSDKVersion);

					envVarValues = new()
					{
						["ANDROID_HOME"] = studioSdkDir,
						["ANDROID_SDK_HOME"] = "",
						["ANDROID_NDK_ROOT"] = ndkDir,
						["NDK_ROOT"] = ndkDir,
						["NDKROOT"] = ndkDir
					};

					string studioDir = GetStudioDir();
					string javaDir = Path.Combine(studioDir, "jbr");

					if (!Directory.Exists(javaDir))
					{
						javaDir = Path.Combine(studioDir, "jre");

						if (!Directory.Exists(javaDir))
						{
							return true;
						}
					}

					if (OperatingSystem.IsMacOS())
					{
						javaDir = Path.Combine(javaDir, "Contents", "Home");
					}

					envVarValues["JAVA_HOME"] = javaDir;
					return true;
				}
				catch (DirectoryNotFoundException)
				{
				}
				catch (InvalidOperationException)
				{
				}
			}

			envVarValues = null;
			return false;
		}

		public override bool TryConvertVersionToInt(string? stringValue, out ulong outValue, string? hint)
		{
			// convert r<num>[letter] to hex
			if (!String.IsNullOrEmpty(stringValue))
			{
				if (String.Equals(hint, "Software", StringComparison.OrdinalIgnoreCase))
				{
					// returning a version with a format similar to the ndk version.
					string versionString = String.Format("{0}{1:00}{2:00}", stringValue, 0, 0);
					if (UInt64.TryParse(versionString, out outValue))
					{
						return true;
					}
				}
				
				Match result = Regex.Match(stringValue, @"^r(\d*)([a-z])?");

				if (result.Success)
				{
					// 8 for number, 8 for letter, 8 for unused patch
					int revisionNumber = 0;
					if (result.Groups[2].Success)
					{
						revisionNumber = (result.Groups[2].Value[0] - 'a') + 1;
					}
					string versionString = String.Format("{0}{1:00}{2:00}", result.Groups[1], revisionNumber, 0);
					return UInt64.TryParse(versionString, out outValue);
				}
			}

			outValue = 0;
			return false;
		}

		//public override SDKStatus PrintSDKInfoAndReturnValidity(LogEventType Verbosity, LogFormatOptions Options, LogEventType ErrorVerbosity, LogFormatOptions ErrorOptions)
		//{
		//	SDKStatus Validity = base.PrintSDKInfoAndReturnValidity(Verbosity, Options, ErrorVerbosity, ErrorOptions);

		//	if (GetInstalledVersion() != GetMainVersion())
		//	{
		//		Log.WriteLine(Verbosity, Options, "Note: Android toolchain NDK {0} recommended ('{1}' was found)", GetMainVersion(), GetInstalledVersion());
		//	}

		//	return Validity;
		//}

		protected override bool PlatformSupportsAutoSDKs()
		{
			return true;
		}

		// prefer auto sdk on android as correct 'manual' sdk detection isn't great at the moment.
		protected override bool PreferAutoSDK()
		{
			return true;
		}

		private static bool ExtractPath(string source, out string path)
		{
			int start = source.IndexOf('"', StringComparison.Ordinal);
			int end = source.LastIndexOf('"');
			if (start != 1 && end != -1 && start < end)
			{
				++start;
				path = source.Substring(start, end - start);
				return true;
			}
			else
			{
				path = "";
			}

			return false;
		}

		public static bool GetPath(ConfigHierarchy ini, string sectionName, string key, out string value)
		{
			string? temp;
			if (ini.TryGetValue(sectionName, key, out temp))
			{
				return ExtractPath(temp, out value);
			}
			else
			{
				value = "";
			}

			return false;
		}

		/// <summary>
		/// checks if the sdk is installed or has been synced
		/// </summary>
		/// <returns></returns>
		protected virtual bool HasAnySDK()
		{
			// The Android SDK is not required to build AndroidTargetPlatform. So for installed builds where its expected another machine will have
			// the SDK setup we can force this to be on to build AndroidTargetPlatform.
			string? forceAndroidSDK = Environment.GetEnvironmentVariable("FORCE_ANDROID_SDK_ENABLED");

			// ANDROID_SDK_HOME defined messes up newer Android Gradle plugin finding of .android so clear it
			Environment.SetEnvironmentVariable("ANDROID_SDK_HOME", null);

			if (!String.IsNullOrEmpty(forceAndroidSDK))
			{
				return true;
			}

			// Set environment variables as needed (allow config overrides)
			CheckEnvironmentVariables(true, Logger);
			
			string? ndkPath = Environment.GetEnvironmentVariable("NDKROOT");
			string? javaPath = Environment.GetEnvironmentVariable("JAVA_HOME");

			// we don't have an NDKROOT specified
			if (String.IsNullOrEmpty(ndkPath))
			{
				Logger.LogInformation("NDKROOT not set");
				return false;
			}

			ndkPath = ndkPath.Replace("\"", "", StringComparison.Ordinal);

			// need a supported llvm
			if (!Directory.Exists(Path.Combine(ndkPath, @"toolchains/llvm")))
			{
				Logger.LogInformation("NDKROOT llvm missing");
				return false;
			}

			// check JDK is valid
			if (String.IsNullOrEmpty(javaPath))
			{
				Logger.LogInformation("JAVA_HOME not set");
				return false;
			}
			javaPath = javaPath.Replace("\"", "", StringComparison.Ordinal);
			string javaReleaseFile = Path.Combine(javaPath, "release");
			if (!File.Exists(javaReleaseFile))
			{
				Logger.LogInformation("JAVA_HOME/release not found: {JavaReleaseFile}", javaReleaseFile);
				return false;
			}

			// check Java version
			int javaVersion = 0;
			string[] javaReleaseLines = File.ReadAllLines(javaReleaseFile);
			foreach (string lineContents in javaReleaseLines)
			{
				if (lineContents.StartsWith("JAVA_VERSION=", StringComparison.Ordinal))
				{
					// JAVA_VERSION="17.0.6"
					int versionStartIndex = lineContents.IndexOf('\"', StringComparison.Ordinal);
					int versionStopIndex = lineContents.IndexOf('.', StringComparison.Ordinal);
					_ = Int32.TryParse(lineContents.AsSpan(versionStartIndex, versionStopIndex - versionStartIndex), out javaVersion);
					break;
				}
			}
			if (javaVersion < 17)
			{
				Logger.LogInformation("JAVA_HOME release too old {JavaVersion}", javaVersion);
				return false;
			}

			return true;
		}
	}
}
