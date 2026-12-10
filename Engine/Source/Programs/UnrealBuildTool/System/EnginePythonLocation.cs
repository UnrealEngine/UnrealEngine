// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Where the engine's checked-in Python lives, for tools (UBT modes, AutomationTool scripts) that need to run it.
	/// Follows the same rule as Python3Versions in Python3.Build.cs, PythonVersions.bat and python_versions.sh: the version is
	/// [Python3] Version= in the engine's Engine.ini hierarchy, else DEFAULT_(platform), else DEFAULT from
	/// Engine/Source/ThirdParty/Python3/PythonVersions.txt, and it lives in Engine/Binaries/ThirdParty/Python3/(DIR_version)/(platform),
	/// where a DIR_ of "." is the unversioned folder. Never build a Python3 path by hand: CheckPythonVersions.py fails a consumer that does.
	/// </summary>
	public static class EnginePythonLocation
	{
		/// <summary>
		/// Engine/Source/ThirdParty/Python3/PythonVersions.txt
		/// </summary>
		public static FileReference DataFile => FileReference.Combine(Unreal.EngineDirectory, "Source", "ThirdParty", "Python3", "PythonVersions.txt");

		/// <summary>
		/// The Python3 platform folder name for the machine this process runs on: Win64, WinArm64, Mac, Linux or LinuxArm64
		/// </summary>
		public static string HostPlatformName
		{
			get
			{
				UnrealTargetPlatform hostPlatform = BuildHostPlatform.Current.Platform;
				// the machine's architecture, not UnrealArch.Host (on Linux that is the default target architecture, x64)
				bool isArm64Host = System.Runtime.InteropServices.RuntimeInformation.OSArchitecture == System.Runtime.InteropServices.Architecture.Arm64;
				if (hostPlatform == UnrealTargetPlatform.Win64)
				{
					return isArm64Host ? "WinArm64" : "Win64";
				}
				if (hostPlatform == UnrealTargetPlatform.Linux)
				{
					return isArm64Host ? "LinuxArm64" : "Linux";
				}
				return hostPlatform.ToString();
			}
		}

		/// <summary>
		/// The engine's Python runtime folder for a Python3 platform folder name (Win64, WinArm64, Mac, Linux), at the given version
		/// or the one the rule above selects. Null when it can't be determined.
		/// </summary>
		/// <param name="platformName">Python3 platform folder name</param>
		/// <param name="version">Major.minor to use instead of the selected version</param>
		public static DirectoryReference? GetBinaryDirectory(string platformName, string? version = null)
		{
			DirectoryReference python3Binaries = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", "ThirdParty", "Python3");
			Dictionary<string, string>? values = ReadDataFile();
			if (values == null)
			{
				// An installed engine without the data file: use the only Python folder this platform has, or the newest
				return FindBinaryDirectoryWithoutDataFile(python3Binaries, platformName);
			}

			if (String.IsNullOrEmpty(version))
			{
				version = GetConfiguredVersion(platformName);
			}
			if (String.IsNullOrEmpty(version) && !values.TryGetValue("DEFAULT_" + platformName, out version))
			{
				values.TryGetValue("DEFAULT", out version);
			}
			if (String.IsNullOrEmpty(version) || !values.TryGetValue("DIR_" + version, out string? dir))
			{
				return null;
			}
			return (dir == ".") ? DirectoryReference.Combine(python3Binaries, platformName) : DirectoryReference.Combine(python3Binaries, dir, platformName);
		}

		/// <summary>
		/// The engine's Python interpreter for a Python3 platform folder name: python.exe on Windows, bin/python3 elsewhere.
		/// Null when the folder can't be determined; the file may not exist (e.g. the engine ships no Linux arm64 Python).
		/// </summary>
		/// <param name="platformName">Python3 platform folder name</param>
		/// <param name="version">Major.minor to use instead of the selected version</param>
		public static FileReference? GetInterpreter(string platformName, string? version = null)
		{
			DirectoryReference? binaryDir = GetBinaryDirectory(platformName, version);
			if (binaryDir == null)
			{
				return null;
			}
			return platformName.StartsWith("Win", StringComparison.Ordinal) ? FileReference.Combine(binaryDir, "python.exe") : FileReference.Combine(binaryDir, "bin", "python3");
		}

		/// <summary>
		/// The engine's Python interpreter for the machine this process runs on. See GetInterpreter.
		/// </summary>
		public static FileReference? GetHostInterpreter()
		{
			return GetInterpreter(HostPlatformName);
		}

		static Dictionary<string, string>? ReadDataFile()
		{
			FileReference dataFilePath = DataFile;
			if (!FileReference.Exists(dataFilePath))
			{
				return null;
			}
			Dictionary<string, string> values = new(StringComparer.Ordinal);
			foreach (string rawLine in FileReference.ReadAllLines(dataFilePath))
			{
				string line = rawLine.Trim();
				int equalsIndex = line.IndexOf('=', StringComparison.Ordinal);
				if (line.Length == 0 || line.StartsWith('#') || equalsIndex <= 0)
				{
					continue;
				}
				values[line.Substring(0, equalsIndex)] = line.Substring(equalsIndex + 1);
			}
			return values;
		}

		static string? GetConfiguredVersion(string platformName)
		{
			UnrealTargetPlatform? platform = platformName switch
			{
				"Win64" or "WinArm64" => UnrealTargetPlatform.Win64,
				"Mac" => UnrealTargetPlatform.Mac,
				"Linux" => UnrealTargetPlatform.Linux,
				"LinuxArm64" => UnrealTargetPlatform.LinuxArm64,
				_ => null
			};
			if (platform == null)
			{
				return null;
			}
			try
			{
				ConfigHierarchy engineIni = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, (DirectoryReference?)null, platform.Value);
				if (engineIni.GetString("Python3", "Version", out string version) && !String.IsNullOrEmpty(version))
				{
					return version;
				}
			}
			catch (Exception)
			{
				// No config available (e.g. a tool running outside an engine tree): fall back to the data file's defaults
			}
			return null;
		}

		static DirectoryReference? FindBinaryDirectoryWithoutDataFile(DirectoryReference python3Binaries, string platformName)
		{
			if (!DirectoryReference.Exists(python3Binaries))
			{
				return null;
			}
			DirectoryReference unversioned = DirectoryReference.Combine(python3Binaries, platformName);
			List<(Version Version, DirectoryReference Dir)> versioned = [];
			foreach (DirectoryReference sub in DirectoryReference.EnumerateDirectories(python3Binaries))
			{
				if (System.Version.TryParse(sub.GetDirectoryName(), out Version? parsed) && DirectoryReference.Exists(DirectoryReference.Combine(sub, platformName)))
				{
					versioned.Add((parsed, DirectoryReference.Combine(sub, platformName)));
				}
			}
			if (versioned.Count > 0)
			{
				return versioned.OrderByDescending(x => x.Version).First().Dir;
			}
			return DirectoryReference.Exists(unversioned) ? unversioned : null;
		}
	}
}
