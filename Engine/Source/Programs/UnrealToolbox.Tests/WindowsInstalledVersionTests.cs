// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using EpicGames.Core;
using Microsoft.Win32;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class WindowsInstalledVersionTests : IDisposable
	{
		readonly DirectoryReference _tempRoot;

		public WindowsInstalledVersionTests()
		{
			_tempRoot = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(WindowsInstalledVersionTests), Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(_tempRoot);
		}

		public void Dispose()
		{
			try
			{
				Directory.Delete(_tempRoot.FullName, recursive: true);
			}
			catch (IOException)
			{
			}
			catch (UnauthorizedAccessException)
			{
			}
		}

		[Theory]
		[InlineData("1.2.1+commit", "1.2.1")]
		[InlineData("1.3.0-dev.138+commit", "1.3.0-dev.138")]
		[InlineData("1.3.0-dev.138", "1.3.0-dev.138")]
		[InlineData("1.2.1.0", "1.2.1.0")]
		[InlineData(null, null)]
		[InlineData(" ", null)]
		[InlineData("+commit", null)]
		public void ProductVersionObservationPreservesReleaseIdentity(string? productVersion, string? expected)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows executable resolution rules.");
			string executable = Path.Combine(_tempRoot.FullName, "Tool.exe");
			File.WriteAllText(executable, String.Empty);

			Assert.Equal(expected, WindowsInstalledVersion.ReadPeProductVersion(true, _tempRoot, "Tool.exe", _ => productVersion));
		}

		[Fact]
		public void PeObservationReturnsExactFileVersionFromAbsoluteEnvironmentAndBareForms()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows executable resolution rules.");

			string deploymentDirectory = Path.Combine(_tempRoot.FullName, "Deployment");
			string absoluteExecutable = Path.Combine(_tempRoot.FullName, "Absolute.exe");
			string bareExecutable = Path.Combine(deploymentDirectory, "Bare");
			Directory.CreateDirectory(deploymentDirectory);
			File.WriteAllText(absoluteExecutable, String.Empty);
			File.WriteAllText(bareExecutable, String.Empty);
			string environmentVariable = $"UnrealToolboxVersionPath{Guid.NewGuid():N}";
			string? previousValue = Environment.GetEnvironmentVariable(environmentVariable, EnvironmentVariableTarget.Process);
			const string ExpectedVersion = " 1.2.3 exact ";
			try
			{
				Environment.SetEnvironmentVariable(environmentVariable, _tempRoot.FullName, EnvironmentVariableTarget.Process);

				Assert.Equal(ExpectedVersion, WindowsInstalledVersion.ReadPeFileVersion(true, new DirectoryReference(deploymentDirectory), absoluteExecutable, _ => ExpectedVersion));
				Assert.Equal(ExpectedVersion, WindowsInstalledVersion.ReadPeFileVersion(true, new DirectoryReference(deploymentDirectory), $"%{environmentVariable}%\\Absolute.exe", _ => ExpectedVersion));
				Assert.Equal(ExpectedVersion, WindowsInstalledVersion.ReadPeFileVersion(true, new DirectoryReference(deploymentDirectory), Path.GetFileName(bareExecutable), _ => ExpectedVersion));
			}
			finally
			{
				Environment.SetEnvironmentVariable(environmentVariable, previousValue, EnvironmentVariableTarget.Process);
			}
		}

		[Fact]
		public void PeObservationDoesNotUseAnUnselectedLaunchWorkingDirectory()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows executable resolution rules.");

			string deploymentDirectory = Path.Combine(_tempRoot.FullName, "Deployment");
			string launchWorkingDirectory = Path.Combine(_tempRoot.FullName, "LaunchWorkingDirectory");
			Directory.CreateDirectory(deploymentDirectory);
			Directory.CreateDirectory(launchWorkingDirectory);
			Directory.CreateDirectory(Path.Combine(launchWorkingDirectory, "OnlyLaunch"));
			File.WriteAllText(Path.Combine(launchWorkingDirectory, "OnlyLaunch", "Tool.exe"), String.Empty);
			int readerCalls = 0;

			string? observedVersion = WindowsInstalledVersion.ReadPeFileVersion(
				true,
				new DirectoryReference(deploymentDirectory),
				@"OnlyLaunch\Tool.exe",
				_ =>
				{
					readerCalls++;
					return "unexpected";
				});

			Assert.Null(observedVersion);
			Assert.Equal(0, readerCalls);
		}

		[Fact]
		public void PeObservationReportsProbeFailureAndReturnsNull()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows executable resolution rules.");

			string executable = Path.Combine(_tempRoot.FullName, "ProbeFailure.exe");
			File.WriteAllText(executable, String.Empty);
			IOException expectedException = new IOException("probe failure");
			Exception? loggedException = null;

			string? observedVersion = WindowsInstalledVersion.ReadPeFileVersion(
				true,
				_tempRoot,
				executable,
				_ => throw expectedException,
				exception => loggedException = exception);

			Assert.Null(observedVersion);
			Assert.Same(expectedException, loggedException);
		}

		[Fact]
		public void PeObservationReportsSecurityFailureAndReturnsNull()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows executable resolution rules.");

			string executable = Path.Combine(_tempRoot.FullName, "SecurityFailure.exe");
			File.WriteAllText(executable, String.Empty);
			System.Security.SecurityException expectedException = new System.Security.SecurityException("security failure");
			Exception? loggedException = null;

			string? observedVersion = WindowsInstalledVersion.ReadPeFileVersion(
				true,
				_tempRoot,
				executable,
				_ => throw expectedException,
				exception => loggedException = exception);

			Assert.Null(observedVersion);
			Assert.Same(expectedException, loggedException);
		}

		[Fact]
		public void ArpObservationAcceptsRegSzAndExpandsRegExpandSzExactlyOnce()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows registry observation rules.");

			WindowsArpDisplayVersionConfig config = new WindowsArpDisplayVersionConfig
			{
				Hive = "currentUser",
				View = "registry64",
				Key = @"Software\Vendor\Sample",
			};
			List<(RegistryHive Hive, RegistryView View, string Key, string ValueName)> reads = new List<(RegistryHive Hive, RegistryView View, string Key, string ValueName)>();
			string environmentVariable = $"UnrealToolboxArpVersion{Guid.NewGuid():N}";
			string nestedEnvironmentVariable = $"UnrealToolboxArpVersionNested{Guid.NewGuid():N}";
			string? previousValue = Environment.GetEnvironmentVariable(environmentVariable, EnvironmentVariableTarget.Process);
			string? previousNestedValue = Environment.GetEnvironmentVariable(nestedEnvironmentVariable, EnvironmentVariableTarget.Process);
			try
			{
				Environment.SetEnvironmentVariable(environmentVariable, "1.2.3", EnvironmentVariableTarget.Process);
				Environment.SetEnvironmentVariable(nestedEnvironmentVariable, $"%{environmentVariable}%", EnvironmentVariableTarget.Process);

				string? version = WindowsInstalledVersion.ReadArpDisplayVersion(
					true,
					config,
					(hive, view, key, valueName) =>
					{
						reads.Add((hive, view, key, valueName));
						return (" 1.2.3 exact ", RegistryValueKind.String);
					});

				Assert.Equal(" 1.2.3 exact ", version);
				Assert.Equal("1.2.3", WindowsInstalledVersion.ReadArpDisplayVersion(true, config, (_, _, _, _) => ($"%{environmentVariable}%", RegistryValueKind.ExpandString)));
				Assert.Equal($"%{environmentVariable}%", WindowsInstalledVersion.ReadArpDisplayVersion(true, config, (_, _, _, _) => ($"%{nestedEnvironmentVariable}%", RegistryValueKind.ExpandString)));
				Assert.Equal(new[] { (RegistryHive.CurrentUser, RegistryView.Registry64, config.Key, "DisplayVersion") }, reads);
			}
			finally
			{
				Environment.SetEnvironmentVariable(environmentVariable, previousValue, EnvironmentVariableTarget.Process);
				Environment.SetEnvironmentVariable(nestedEnvironmentVariable, previousNestedValue, EnvironmentVariableTarget.Process);
			}
		}

		[Fact]
		public void ArpObservationRejectsBlankMissingAndWrongKindValues()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows registry observation rules.");

			WindowsArpDisplayVersionConfig config = new WindowsArpDisplayVersionConfig
			{
				Hive = "localMachine",
				View = "registry32",
				Key = @"Software\Vendor\Sample",
			};

			Assert.Null(WindowsInstalledVersion.ReadArpDisplayVersion(true, config, (_, _, _, _) => (" ", RegistryValueKind.String)));
			Assert.Null(WindowsInstalledVersion.ReadArpDisplayVersion(true, config, (_, _, _, _) => null));
			Assert.Null(WindowsInstalledVersion.ReadArpDisplayVersion(true, config, (_, _, _, _) => ("1.2.3", RegistryValueKind.DWord)));
		}

		[Fact]
		public void ArpObservationReportsProbeFailureAndReturnsNull()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows registry observation rules.");

			WindowsArpDisplayVersionConfig config = new WindowsArpDisplayVersionConfig
			{
				Hive = "currentUser",
				View = "registry64",
				Key = @"Software\Vendor\Sample",
			};
			UnauthorizedAccessException expectedException = new UnauthorizedAccessException("registry failure");
			Exception? loggedException = null;

			string? observedVersion = WindowsInstalledVersion.ReadArpDisplayVersion(
				true,
				config,
				(_, _, _, _) => throw expectedException,
				exception => loggedException = exception);

			Assert.Null(observedVersion);
			Assert.Same(expectedException, loggedException);
		}

		[Fact]
		public void OffWindowsExecutableRegistryAndVersionObservationReturnNull()
		{
			int peReaderCalls = 0;
			int arpReaderCalls = 0;
			int msiReaderCalls = 0;
			WindowsArpDisplayVersionConfig config = new WindowsArpDisplayVersionConfig
			{
				Hive = "currentUser",
				View = "registry32",
				Key = @"Software\Vendor\Sample",
			};

			Assert.Null(WindowsInstalledVersion.ReadPeFileVersion(false, _tempRoot, Path.Combine(_tempRoot.FullName, "Missing.exe"), _ =>
			{
				peReaderCalls++;
				return "unexpected";
			}));
			Assert.Null(WindowsInstalledVersion.ReadArpDisplayVersion(false, config, (_, _, _, _) =>
			{
				arpReaderCalls++;
				return ("unexpected", RegistryValueKind.String);
			}));
			Assert.Null(WindowsInstalledVersion.ReadMsiProductVersion(
				false,
				new MsiProductInstance("ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF", MsiInstallContext.Machine, null),
				_ =>
				{
					msiReaderCalls++;
					return "unexpected";
				}));
			Assert.Equal(0, peReaderCalls);
			Assert.Equal(0, arpReaderCalls);
			Assert.Equal(0, msiReaderCalls);
		}

		[Fact]
		public void MsiObservationUsesReconciledPersistedInstance()
		{
			MsiProductInstance instance = new MsiProductInstance("ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF", MsiInstallContext.UserManaged, "S-1-5-21-current");
			MsiProductInstance? observedInstance = null;

			string? version = WindowsInstalledVersion.ReadMsiProductVersion(true, instance, value =>
			{
				observedInstance = value;
				return "1.2.3";
			});

			Assert.Equal("1.2.3", version);
			Assert.Equal(instance, observedInstance);
		}

		[Fact]
		public void MsiObservationReturnsExactVersionString()
		{
			MsiProductInstance instance = new MsiProductInstance("ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF", MsiInstallContext.Machine, null);

			Assert.Equal(" 2026.08 exact ", WindowsInstalledVersion.ReadMsiProductVersion(true, instance, _ => " 2026.08 exact "));
		}

		[Fact]
		public void MsiObservationReportsProbeFailureAndReturnsNull()
		{
			MsiProductInstance instance = new MsiProductInstance("ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF", MsiInstallContext.Machine, null);
			IOException expectedException = new IOException("probe failure");
			Exception? loggedException = null;

			string? version = WindowsInstalledVersion.ReadMsiProductVersion(true, instance, _ => throw expectedException, exception => loggedException = exception);

			Assert.Null(version);
			Assert.Same(expectedException, loggedException);
		}

		[Fact]
		public void MsiObservationDoesNotSwallowProgrammingErrors()
		{
			MsiProductInstance instance = new MsiProductInstance("ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF", MsiInstallContext.Machine, null);

			Assert.Throws<InvalidOperationException>(() => WindowsInstalledVersion.ReadMsiProductVersion(true, instance, _ => throw new InvalidOperationException("programming error")));
		}
	}
}
