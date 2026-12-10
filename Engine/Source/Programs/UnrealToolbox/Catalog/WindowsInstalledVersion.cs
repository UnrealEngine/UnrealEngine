// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Runtime.Versioning;
using EpicGames.Core;
using Microsoft.Win32;

#nullable enable

namespace UnrealToolbox
{
	internal static class WindowsInstalledVersion
	{
		internal delegate string? PeFileVersionReader(string executable);
		internal delegate (string Value, RegistryValueKind Kind)? ArpDisplayVersionReader(RegistryHive hive, RegistryView view, string key, string valueName);

		internal static string? ReadMsiProductVersion(bool isWindows, MsiProductInstance instance, MsiProductVersionReader versionReader, Action<Exception>? failureLogger = null)
		{
			if (!isWindows)
			{
				return null;
			}

			try
			{
				string? version = versionReader(instance);
				return String.IsNullOrWhiteSpace(version) ? null : version;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is ArgumentException || ex is System.ComponentModel.Win32Exception)
			{
				failureLogger?.Invoke(ex);
				return null;
			}
		}

		internal static string? ReadPeFileVersion(DirectoryReference? deploymentDirectory, string? configuredPath, Action<Exception>? failureLogger = null)
			=> ReadPeFileVersion(OperatingSystem.IsWindows(), deploymentDirectory, configuredPath, executable => FileVersionInfo.GetVersionInfo(executable).FileVersion, failureLogger);

		internal static string? ReadPeProductVersion(DirectoryReference? deploymentDirectory, string? configuredPath, Action<Exception>? failureLogger = null)
			=> ReadPeProductVersion(OperatingSystem.IsWindows(), deploymentDirectory, configuredPath, executable => FileVersionInfo.GetVersionInfo(executable).ProductVersion, failureLogger);

		internal static string? ReadPeProductVersion(bool isWindows, DirectoryReference? deploymentDirectory, string? configuredPath, PeFileVersionReader productVersionReader, Action<Exception>? failureLogger = null)
		{
			string? version = ReadPeFileVersion(isWindows, deploymentDirectory, configuredPath, productVersionReader, failureLogger);
			if (version == null)
			{
				return null;
			}

			int buildMetadataIndex = version.IndexOf('+', StringComparison.Ordinal);
			string releaseVersion = buildMetadataIndex < 0 ? version : version[..buildMetadataIndex];
			return String.IsNullOrWhiteSpace(releaseVersion) ? null : releaseVersion;
		}

		internal static string? ReadPeFileVersion(bool isWindows, DirectoryReference? deploymentDirectory, string? configuredPath, PeFileVersionReader peFileVersionReader, Action<Exception>? failureLogger = null)
		{
			if (!isWindows || String.IsNullOrWhiteSpace(configuredPath))
			{
				return null;
			}

			try
			{
				string expandedPath = Environment.ExpandEnvironmentVariables(configuredPath);
				string? executable;
				if (Path.IsPathFullyQualified(expandedPath))
				{
					executable = File.Exists(expandedPath) ? expandedPath : null;
				}
				else if (deploymentDirectory != null && IsBareExecutableName(expandedPath))
				{
					executable = ToolCommand.ResolveExistingExecutable(deploymentDirectory.FullName, null, expandedPath);
				}
				else
				{
					executable = null;
				}

				if (executable == null)
				{
					return null;
				}

				string? version = peFileVersionReader(executable);
				return String.IsNullOrWhiteSpace(version) ? null : version;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is ArgumentException || ex is System.ComponentModel.Win32Exception || ex is System.Security.SecurityException)
			{
				failureLogger?.Invoke(ex);
				return null;
			}
		}

		internal static string? ReadArpDisplayVersion(WindowsArpDisplayVersionConfig? config, Action<Exception>? failureLogger = null)
			=> OperatingSystem.IsWindows() ? ReadArpDisplayVersion(true, config, ReadArpDisplayVersionValue, failureLogger) : null;

		[SupportedOSPlatform("windows")]
		internal static string? ReadArpDisplayVersion(bool isWindows, WindowsArpDisplayVersionConfig? config, ArpDisplayVersionReader arpDisplayVersionReader, Action<Exception>? failureLogger = null)
		{
			if (!isWindows || config == null || !TryGetRegistryHive(config.Hive, out RegistryHive hive) || !TryGetRegistryView(config.View, out RegistryView view) || String.IsNullOrWhiteSpace(config.Key))
			{
				return null;
			}

			try
			{
				(string Value, RegistryValueKind Kind)? value = arpDisplayVersionReader(hive, view, config.Key, "DisplayVersion");
				if (!value.HasValue)
				{
					return null;
				}
				(string Value, RegistryValueKind Kind) registryValue = value.Value;
				string? version = registryValue.Kind switch
				{
					RegistryValueKind.String => registryValue.Value,
					RegistryValueKind.ExpandString => Environment.ExpandEnvironmentVariables(registryValue.Value),
					_ => null,
				};
				return String.IsNullOrWhiteSpace(version) ? null : version;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is ArgumentException || ex is System.Security.SecurityException)
			{
				failureLogger?.Invoke(ex);
				return null;
			}
		}

		static bool IsBareExecutableName(string path)
			=> !String.IsNullOrWhiteSpace(path)
				&& !path.Contains('\\', StringComparison.Ordinal)
				&& !path.Contains('/', StringComparison.Ordinal)
				&& !path.Contains(':', StringComparison.Ordinal);

		[SupportedOSPlatform("windows")]
		static bool TryGetRegistryHive(string hiveName, out RegistryHive hive)
		{
			if (String.Equals(hiveName, "currentUser", StringComparison.Ordinal))
			{
				hive = RegistryHive.CurrentUser;
				return true;
			}
			if (String.Equals(hiveName, "localMachine", StringComparison.Ordinal))
			{
				hive = RegistryHive.LocalMachine;
				return true;
			}
			hive = default;
			return false;
		}

		[SupportedOSPlatform("windows")]
		static bool TryGetRegistryView(string viewName, out RegistryView view)
		{
			if (String.Equals(viewName, "registry32", StringComparison.Ordinal))
			{
				view = RegistryView.Registry32;
				return true;
			}
			if (String.Equals(viewName, "registry64", StringComparison.Ordinal))
			{
				view = RegistryView.Registry64;
				return true;
			}
			view = default;
			return false;
		}

		[SupportedOSPlatform("windows")]
		static (string Value, RegistryValueKind Kind)? ReadArpDisplayVersionValue(RegistryHive hive, RegistryView view, string key, string valueName)
		{
			using RegistryKey baseKey = RegistryKey.OpenBaseKey(hive, view);
			using RegistryKey? arpKey = baseKey.OpenSubKey(key);
			if (arpKey == null)
			{
				return null;
			}

			object? value = arpKey.GetValue(valueName, null, RegistryValueOptions.DoNotExpandEnvironmentNames);
			return value is string stringValue ? (stringValue, arpKey.GetValueKind(valueName)) : null;
		}
	}
}
