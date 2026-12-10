// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class LinuxSelfUpdateTests
	{
		[Theory]
		[InlineData(true, false, "", true)]
		[InlineData(false, true, "", false)]
		[InlineData(false, true, " ", false)]
		[InlineData(false, true, "example-toolbox-linux", true)]
		[InlineData(false, false, "example-toolbox-linux", false)]
		public void LinuxSelfUpdatesOnlyWhenTheProfileNamesALinuxBuild(bool isWindows, bool isLinux, string linuxToolId, bool expected)
		{
			SelfUpdateDeploySettings settings = new SelfUpdateDeploySettings { LinuxToolId = linuxToolId };

			Assert.Equal(expected, settings.IsSupported(isWindows, isLinux));
			Assert.Equal(expected, Program.ShouldCreateSelfUpdateState(Array.Empty<string>(), settings.IsSupported(isWindows, isLinux)));
		}

		[Theory]
		[InlineData("-DataDir=/home/user/Toolbox Test")]
		[InlineData("-datadir=/home/user/Toolbox Test")]
		public void SideBySideCopiesLeaveUpdatesToTheMainInstall(string dataDirArgument)
		{
			Assert.False(Program.ShouldCreateSelfUpdateState(new[] { "-Quiet", dataDirArgument }, isSupported: true));
			Assert.True(Program.ShouldCreateSelfUpdateState(new[] { "-Quiet" }, isSupported: true));
		}

		[Theory]
		[InlineData(null, false)]
		[InlineData("""{ "version": "dev" }""", false)]
		[InlineData("""{ "version": "6.0.0-59931097" }""", true)]
		public void OnlyVersionedBuildsTakePartInSelfUpdate(string? versionFile, bool expected)
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("UnrealToolbox-Version-");
			try
			{
				if (versionFile != null)
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Version.json"), versionFile);
				}

				Assert.Equal(expected, SelfUpdateState.CanUpdate(new DirectoryReference(directory.FullName)));
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void LinuxUpdatesFromItsOwnBuild()
		{
			SelfUpdateDeploySettings settings = new SelfUpdateDeploySettings { ToolId = "example-toolbox", LinuxToolId = "example-toolbox-linux" };

			Assert.Equal("example-toolbox-linux", settings.GetToolId(isLinux: true));
			Assert.Equal("example-toolbox", settings.GetToolId(isLinux: false));
		}

		[Fact]
		public void LinuxRuntimeEnablesOnlySelfUpdate()
		{
			DeploySettings settings = new DeploySettings();
			settings.SelfUpdate.LinuxToolId = "example-toolbox-linux";
			settings.HordeAgent.Enabled = true;
			settings.GitHubMarketplace.Enabled = true;
			settings.UnrealGameSyncMarketplace.Enabled = true;

			App.RuntimeFeatures features = App.GetRuntimeFeatures(settings, isWindows: false, isLinux: true);

			Assert.True(features.SelfUpdateEnabled);
			Assert.False(features.HordeAgentEnabled);
			Assert.False(features.GitHubMarketplaceEnabled);
			Assert.False(features.UnrealGameSyncMarketplaceEnabled);
		}

		[Fact]
		public void LinuxRuntimeKeepsSelfUpdateOffWithoutALinuxBuildOrWhenDisabled()
		{
			DeploySettings withoutLinuxBuild = new DeploySettings();
			DeploySettings disabled = new DeploySettings();
			disabled.SelfUpdate.LinuxToolId = "example-toolbox-linux";
			disabled.SelfUpdate.Enabled = false;

			Assert.False(App.GetRuntimeFeatures(withoutLinuxBuild, isWindows: false, isLinux: true).SelfUpdateEnabled);
			Assert.False(App.GetRuntimeFeatures(disabled, isWindows: false, isLinux: true).SelfUpdateEnabled);
		}

		[Fact]
		public void AppEntriesStartTheInstalledCopyWhileItExists()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("UnrealToolbox-AppEntries-");
			try
			{
				string current = Path.Combine(directory.FullName, "Latest", "UnrealToolbox.dll");
				string installed = Path.Combine(directory.FullName, "Installed", "UnrealToolbox.dll");

				Assert.Equal(current, App.GetAppEntryAssemblyFile(current, null));
				Assert.Equal(current, App.GetAppEntryAssemblyFile(current, installed));

				Directory.CreateDirectory(Path.GetDirectoryName(installed)!);
				File.WriteAllText(installed, String.Empty);
				Assert.Equal(installed, App.GetAppEntryAssemblyFile(current, installed));
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void InstalledCopyHasNoOtherInstalledApp()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("UnrealToolbox-InstalledApp-");
			try
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Update.json"), """{"launchApp":"/opt/Unreal Toolbox/UnrealToolbox.dll"}""");

				SelfUpdateState state = new SelfUpdateState(new DirectoryReference(directory.FullName), Array.Empty<string>(),
					$"UnrealToolbox-Test-{Guid.NewGuid():N}", TimeSpan.FromSeconds(5), currentVersion: "1.0.0");

				Assert.Null(state.InstalledApp);
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}
	}
}
