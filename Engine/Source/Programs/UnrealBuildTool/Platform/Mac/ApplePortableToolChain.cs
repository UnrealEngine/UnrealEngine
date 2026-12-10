// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	internal class ApplePortableToolChainInfo
	{
		public bool IsValid { get; }
		public FileReference? ClangPath { get; }
		public DirectoryReference? OSSHeadersPath { get; }
		public DirectoryReference? ClangBasePath { get; }
		public DirectoryReference? LibCxxIncludePath { get; }
		public DirectoryReference? ClangBuiltinIncludePath { get; }
		public string? SDKVersion { get; }

		/// <summary>
		/// The toolchain's libLTO, or null when it ships none. Xcode's libLTO can't read LTO bitcode from a newer LLVM than its own,
		/// so LTO links of objects this toolchain compiled must load this one instead.
		/// </summary>
		public FileReference? LibLTOPath { get; }

		public ApplePortableToolChainInfo(ILogger logger)
		{
			IsValid = false;
			
			DirectoryReference? hostAutoSdkDir = TryGetAutoSDKDir();
			if (hostAutoSdkDir == null)
			{
				logger.LogDebug("Auto SDK HostMac directory not found, portable toolchain unavailable");
				return;
			}

			DirectoryReference appleToolchainDir = DirectoryReference.Combine(hostAutoSdkDir, "Apple");
			if (!DirectoryReference.Exists(appleToolchainDir))
			{
				logger.LogDebug("Apple directory not found at {Path}", appleToolchainDir);
				return;
			}

			string? clangSubdir = GetConfigValue("ClangSubdir");
			string? ossHeadersSubdir = GetConfigValue("OSSHeadersSubdir");

			if (String.IsNullOrEmpty(clangSubdir) || String.IsNullOrEmpty(ossHeadersSubdir))
			{
				logger.LogDebug("AppleOpenSource_SDK.json config missing required paths");
				return;
			}

			SDKVersion = ResolveVersion(appleToolchainDir, logger);
			if (SDKVersion == null)
			{
				logger.LogDebug("No valid Apple portable toolchain version found in {Path}", appleToolchainDir);
				return;
			}

			DirectoryReference versionDir = DirectoryReference.Combine(appleToolchainDir, SDKVersion);
			FileReference clang = FileReference.Combine(versionDir, clangSubdir);
			DirectoryReference ossHeaders = DirectoryReference.Combine(versionDir, ossHeadersSubdir);

			if (!FileReference.Exists(clang))
			{
				logger.LogDebug("Portable toolchain clang not found at {Path}", clang);
				return;
			}

			DirectoryReference ossIncludePath = DirectoryReference.Combine(ossHeaders, "usr", "include");
			if (!DirectoryReference.Exists(ossIncludePath))
			{
				logger.LogDebug("Apple OSS headers not found at {Path}", ossIncludePath);
				return;
			}

			DirectoryReference clangBase = clang.Directory.ParentDirectory!;

			DirectoryReference libCxxInclude = DirectoryReference.Combine(clangBase, "include", "c++", "v1");
			if (!DirectoryReference.Exists(libCxxInclude))
			{
				logger.LogWarning("libc++ headers not found at {Path}", libCxxInclude);
				return;
			}

			DirectoryReference? clangBuiltinInclude = null;
			DirectoryReference clangLibDir = DirectoryReference.Combine(clangBase, "lib", "clang");

			if (DirectoryReference.Exists(clangLibDir))
			{
				foreach (DirectoryReference versionSubDir in DirectoryReference.EnumerateDirectories(clangLibDir))
				{
					DirectoryReference includePath = DirectoryReference.Combine(versionSubDir, "include");
					if (DirectoryReference.Exists(includePath))
					{
						clangBuiltinInclude = includePath;
						break;
					}
				}
			}

			if (clangBuiltinInclude == null)
			{
				logger.LogWarning("Clang builtin headers not found in {Path}", clangLibDir);
				return;
			}

			ClangPath = clang;
			OSSHeadersPath = ossHeaders;
			ClangBasePath = clangBase;
			LibCxxIncludePath = libCxxInclude;
			ClangBuiltinIncludePath = clangBuiltinInclude;

			FileReference libLTO = FileReference.Combine(clangBase, "lib", "libLTO.dylib");
			LibLTOPath = FileReference.Exists(libLTO) ? libLTO : null;

			IsValid = true;
		}

		public static string? ResolveVersion(DirectoryReference appleToolchainDir, ILogger logger)
		{
			string? mainVersion = GetConfigValue("MainVersion");
			if (!String.IsNullOrEmpty(mainVersion))
			{
				DirectoryReference versionDir = DirectoryReference.Combine(appleToolchainDir, mainVersion);
				if (DirectoryReference.Exists(versionDir))
				{
					return mainVersion;
				}
				logger.LogDebug("MainVersion '{Version}' specified but directory not found at {Path}", mainVersion, versionDir);
			}

			// Try to select based on Xcode version mapping
			string? mappedVersion = ResolveVersionFromXcodeMapping(appleToolchainDir, logger);
			if (mappedVersion != null)
			{
				return mappedVersion;
			}

			logger.LogDebug("No suitable portable toolchain was found.");

			return null;
		}

		/// <summary>
		/// Resolves toolchain version based on XcodeToToolchainVersion mapping.
		/// </summary>
		private static string? ResolveVersionFromXcodeMapping(DirectoryReference appleToolchainDir, ILogger logger)
		{
			// Get the installed Xcode version
			string? xcodeVersionString = ApplePlatformSDK.InstalledXcodeVersion.Value;
			if (String.IsNullOrEmpty(xcodeVersionString))
			{
				return null;
			}

			if (!Version.TryParse(xcodeVersionString, out Version? xcodeVersion))
			{
				logger.LogDebug("Failed to parse Xcode version: {Version}", xcodeVersionString);
				return null;
			}

			// Get the mapping array from config
			string[]? mappings = GetConfigArray("XcodeToToolchainVersion");
			if (mappings == null || mappings.Length == 0)
			{
				return null;
			}

			// Find the matching toolchain prefix (iterate in reverse for highest match)
			string? toolchainPrefix = null;
			for (int mappingIndex = mappings.Length - 1; mappingIndex >= 0; mappingIndex--)
			{
				string[] parts = mappings[mappingIndex].Split('-');
				if (parts.Length != 2)
				{
					continue;
				}

				if (Version.TryParse(parts[0], out Version? mappingVersion) && xcodeVersion >= mappingVersion)
				{
					toolchainPrefix = parts[1];
					Log.TraceInformationOnce("Xcode {0} mapped to toolchain prefix {1}", xcodeVersion, toolchainPrefix);
					break;
				}
			}

			if (toolchainPrefix == null)
			{
				return null;
			}

			// Find directory starting with this prefix
			if (!DirectoryReference.Exists(appleToolchainDir))
			{
				return null;
			}

			foreach (DirectoryReference dir in DirectoryReference.EnumerateDirectories(appleToolchainDir))
			{
				string dirName = dir.GetDirectoryName();
				if (dirName.StartsWith(toolchainPrefix + "_", StringComparison.OrdinalIgnoreCase))
				{
					return dirName;
				}
			}

			logger.LogDebug("No directory found with prefix {Prefix}", toolchainPrefix);
			return null;
		}

		private static DirectoryReference? TryGetAutoSDKDir()
		{
			string? sdksRoot = Environment.GetEnvironmentVariable("UE_SDKS_ROOT");
			if (String.IsNullOrEmpty(sdksRoot))
			{
				return null;
			}

			DirectoryReference hostDir = DirectoryReference.Combine(new DirectoryReference(sdksRoot), "HostMac");
			return DirectoryReference.Exists(hostDir) ? hostDir : null;
		}

		private static readonly Lazy<JsonObject> s_cachedConfig = new(LoadConfig);

		private static string? GetConfigValue(string key)
		{
			if (s_cachedConfig.Value.TryGetStringField(key, out string? value))
			{
				return value;
			}

			return null;
		}

		private static string[]? GetConfigArray(string key)
		{
			if (s_cachedConfig.Value.TryGetStringArrayField(key, out string[]? values))
			{
				return values;
			}

			return null;
		}

		private static JsonObject LoadConfig()
		{
			FileReference configFile = FileReference.Combine(
				Unreal.EngineDirectory,
				"Config",
				"Apple",
				"AppleOpenSource_SDK.json");

			if (FileReference.Exists(configFile) && JsonObject.TryRead(configFile, out JsonObject? config))
			{
				return config;
			}

			return new JsonObject();
		}
	}
}
