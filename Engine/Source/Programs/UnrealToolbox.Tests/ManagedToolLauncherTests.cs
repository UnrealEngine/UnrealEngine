// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

extern alias ToolboxCli;

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using Microsoft.Win32;
using Xunit;
using CliProgram = ToolboxCli::UnrealToolbox.Cli.Program;
using LocalCommands = ToolboxCli::UnrealToolbox.Cli.ManagedToolCommands;

namespace UnrealToolbox.Tests
{
	public class ManagedToolLauncherTests
	{
		public static bool IsWindows => OperatingSystem.IsWindows();

		[Fact]
		public void ResolverSelectsOnlyDurableCurrentAndPersistedManagedRoot()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Prepare();
			string next = Path.Combine(environment.ToolsRoot, LaunchEnvironment.ToolId, "000000000000000000000002");
			Directory.CreateDirectory(next);
			File.WriteAllText(Path.Combine(next, "Toolbox.json"), """{"launchers":{"gui":{"command":{"fileName":"NeverSelected.exe"}}}}""");
			ToolLaunchResolution resolution = ToolLaunchResolver.Resolve(environment.DataDir, LaunchEnvironment.ToolId, "gui");
			Assert.Equal(LaunchEnvironment.DeploymentId, resolution.DeploymentId);
			Assert.Equal(environment.DeploymentDirectory, resolution.Directory);
			Assert.Equal("App.exe", resolution.Launcher.Command.FileName);
			environment.WriteCatalog(current: false);
			Assert.Throws<InvalidDataException>(() => ToolLaunchResolver.Resolve(environment.DataDir, LaunchEnvironment.ToolId, "gui"));
		}

		[Fact]
		public void ResolverRejectsUnownedOrToolOwnedCurrent()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Prepare();
			File.WriteAllText(environment.OwnershipMarker, "another-tool");
			Assert.Throws<InvalidDataException>(() => ToolLaunchResolver.Resolve(environment.DataDir, LaunchEnvironment.ToolId, "gui"));
			File.WriteAllText(environment.OwnershipMarker, LaunchEnvironment.ToolId, new UTF8Encoding(false));
			environment.WriteCatalog(toolOwned: true);
			Assert.Throws<InvalidDataException>(() => ToolLaunchResolver.Resolve(environment.DataDir, LaunchEnvironment.ToolId, "gui"));
		}

		[Fact]
		public void SharedLaunchLeasesExcludeMutationUntilEveryReaderExits()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			using (IDisposable first = ToolLaunchLease.AcquireRead(environment.DataDir, LaunchEnvironment.ToolId))
			{
				using IDisposable second = ToolLaunchLease.AcquireRead(environment.DataDir, LaunchEnvironment.ToolId);
				Assert.Null(ToolLaunchLease.TryAcquireMutation(environment.DataDir, LaunchEnvironment.ToolId));
			}
			using (IDisposable mutation = Assert.IsAssignableFrom<IDisposable>(ToolLaunchLease.TryAcquireMutation(environment.DataDir, LaunchEnvironment.ToolId)))
			{
				IOException error = Assert.Throws<IOException>(() => ToolLaunchLease.AcquireRead(environment.DataDir, LaunchEnvironment.ToolId));
				Assert.Contains("updated", error.Message);
			}
			using IDisposable released = ToolLaunchLease.AcquireRead(environment.DataDir, LaunchEnvironment.ToolId);
		}

		[Fact]
		public void LaunchLeasesPropagateUnrelatedDirectoryIoErrors()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			string directory = Path.GetDirectoryName(ManagedToolLaunchRegistration.GetLauncherPath(environment.DataDir, LaunchEnvironment.ToolId, "gui"))!;
			Directory.CreateDirectory(Path.GetDirectoryName(directory)!);
			File.WriteAllText(directory, "user file");
			IOException expected = Assert.Throws<IOException>(() => Directory.CreateDirectory(directory));
			IOException read = Assert.Throws<IOException>(() => ToolLaunchLease.AcquireRead(environment.DataDir, LaunchEnvironment.ToolId));
			IOException mutation = Assert.Throws<IOException>(() => ToolLaunchLease.TryAcquireMutation(environment.DataDir, LaunchEnvironment.ToolId));
			Assert.Equal(expected.HResult, read.HResult);
			Assert.Equal(expected.HResult, mutation.HResult);
			Assert.Null(read.InnerException);
			Assert.Null(mutation.InnerException);
			Assert.Equal("user file", File.ReadAllText(directory));
		}

		[Fact]
		public void LaunchWorkingDirectoryDefaultsToCallerAndExplicitRelativeDirectoryUsesDeployment()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Prepare();
			ToolLaunchResolution resolution = ToolLaunchResolver.Resolve(environment.DataDir, LaunchEnvironment.ToolId, "gui");
			ProcessStartInfo caller = resolution.CreateStartInfo(environment.Root, new[] { "" });
			Assert.Equal(environment.Root, caller.WorkingDirectory);
			Assert.False(caller.UseShellExecute);
			Assert.False(caller.RedirectStandardOutput);
			Assert.False(caller.RedirectStandardInput);
			Assert.False(caller.RedirectStandardError);
			Assert.Equal("", Assert.Single(caller.ArgumentList));
			environment.Config.Launchers!["gui"].Command.WorkingDirectory = "working";
			Directory.CreateDirectory(Path.Combine(environment.DeploymentDirectory, "working"));
			environment.SaveManifest();
			ToolLaunchResolution configured = ToolLaunchResolver.Resolve(environment.DataDir, LaunchEnvironment.ToolId, "gui");
			Assert.Equal(Path.Combine(environment.DeploymentDirectory, "working"), configured.CreateStartInfo(environment.Root, Array.Empty<string>()).WorkingDirectory);
		}

		[Fact]
		public void FinalizationRestoresMissingRegistrationsAndPrunesOnlyUnchangedOwnedFiles()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].CommandAlias = "old";
			environment.Config.Launchers["gui"].StartMenuName = "Old menu";
			environment.Prepare();
			string oldAlias = Path.Combine(environment.DataDir, "Commands", "old.cmd");
			File.WriteAllText(oldAlias, "user edited alias");
			environment.Config.Launchers["gui"].CommandAlias = "new";
			environment.Config.Launchers["gui"].StartMenuName = "New menu";
			environment.SaveManifest();
			environment.Prepare();
			string newMenu = Path.Combine(environment.Platform.ProgramsDirectory, "Unreal Toolbox", "New menu.lnk");
			File.Delete(newMenu);
			environment.Complete();
			Assert.True(File.Exists(newMenu));
			Assert.True(File.Exists(Path.Combine(environment.DataDir, "Commands", "new.cmd")));
			Assert.False(File.Exists(Path.Combine(environment.Platform.ProgramsDirectory, "Unreal Toolbox", "Old menu.lnk")));
			Assert.Equal("user edited alias", File.ReadAllText(oldAlias));
			ManagedToolLaunchRegistration.RemoveOwned(environment.DataDir, LaunchEnvironment.ToolId);
			Assert.Equal("user edited alias", File.ReadAllText(oldAlias));
			Assert.False(File.Exists(Path.Combine(environment.DataDir, "Commands", "new.cmd")));
		}

		[Fact]
		public void FinalizationReassignsOwnedAliasAndMenuOnlyAfterActivation()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].CommandAlias = "app";
			environment.Config.Launchers["gui"].StartMenuName = "Tool menu";
			environment.Prepare();
			string alias = Path.Combine(environment.DataDir, "Commands", "app.cmd");
			string menu = Path.Combine(environment.Platform.ProgramsDirectory, "Unreal Toolbox", "Tool menu.lnk");
			string oldAlias = File.ReadAllText(alias);
			ToolLaunchShortcut oldShortcut = environment.Platform.ReadShortcut(menu);
			environment.Config.Launchers.Clear();
			environment.Config.Launchers["console"] = new ToolLauncher { CommandAlias = "app", StartMenuName = "Tool menu" };
			environment.Prepare();
			Assert.Equal(oldAlias, File.ReadAllText(alias));
			Assert.Equal(oldShortcut, environment.Platform.ReadShortcut(menu));
			environment.Complete();
			Assert.Contains(" console -- ", File.ReadAllText(alias));
			ToolLaunchShortcut shortcut = environment.Platform.ReadShortcut(menu);
			string script = Encoding.Unicode.GetString(Convert.FromBase64String(shortcut.Arguments.Split(' ')[^1]));
			Assert.Contains("'run' 'launcher-test' 'console'", script);
			Assert.False(File.Exists(ManagedToolLaunchRegistration.GetLauncherPath(environment.DataDir, LaunchEnvironment.ToolId, "gui")));
		}

		[Fact]
		public void PreparationPreservesConflictingUserEntriesAndCleanupWithoutStateDoesNothing()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			string untouchedData = Path.Combine(environment.Root, "no-registration");
			ManagedToolLaunchRegistration.RemoveOwned(untouchedData, LaunchEnvironment.ToolId);
			Assert.False(Directory.Exists(untouchedData));
			environment.Config.Launchers!["gui"].CommandAlias = "app";
			environment.Prepare();
			string alias = Path.Combine(environment.DataDir, "Commands", "app.cmd");
			File.WriteAllText(alias, "user replacement");
			Assert.Throws<IOException>(environment.Prepare);
			Assert.Equal("user replacement", File.ReadAllText(alias));
			Assert.Equal(LaunchEnvironment.DeploymentId, ToolLaunchResolver.Resolve(environment.DataDir, LaunchEnvironment.ToolId, "gui").DeploymentId);
		}

		[Fact]
		public void PreparationRetriesAfterPartialShortcutWriteWithoutPublishingPartialContents()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].StartMenuName = "Tool menu";
			string menu = Path.Combine(environment.Platform.ProgramsDirectory, "Unreal Toolbox", "Tool menu.lnk");
			ToolLaunchRegistrationPlatform platform = environment.Platform;
			IOException failure = new IOException("Interrupted shortcut write.");
			environment.Platform = platform with
			{
				WriteShortcut = (file, shortcut) =>
				{
					File.WriteAllText(file, "partial shortcut");
					throw failure;
				},
			};
			Assert.Same(failure, Assert.Throws<IOException>(environment.Prepare));
			Assert.False(File.Exists(menu));
			Assert.Empty(Directory.EnumerateFiles(Path.GetDirectoryName(menu)!));
			environment.Platform = platform;
			environment.Prepare();
			Assert.NotNull(platform.ReadShortcut(menu));
			Assert.Equal(menu, Assert.Single(Directory.EnumerateFiles(Path.GetDirectoryName(menu)!)));
			ManagedToolLaunchRegistration.RemoveOwned(environment.DataDir, LaunchEnvironment.ToolId);
			Assert.False(File.Exists(menu));
		}

		[Fact]
		public void PreparationDoesNotOverwriteOrClaimDestinationCreatedDuringShortcutWrite()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].StartMenuName = "Tool menu";
			string menu = Path.Combine(environment.Platform.ProgramsDirectory, "Unreal Toolbox", "Tool menu.lnk");
			ToolLaunchRegistrationPlatform platform = environment.Platform;
			environment.Platform = platform with
			{
				WriteShortcut = (file, shortcut) =>
				{
					platform.WriteShortcut(file, shortcut);
					File.WriteAllText(menu, "external registration");
				},
			};
			Assert.Throws<IOException>(environment.Prepare);
			Assert.Equal("external registration", File.ReadAllText(menu));
			Assert.Equal(menu, Assert.Single(Directory.EnumerateFiles(Path.GetDirectoryName(menu)!)));
			ManagedToolLaunchRegistration.RemoveOwned(environment.DataDir, LaunchEnvironment.ToolId);
			Assert.Equal("external registration", File.ReadAllText(menu));
		}

		[Fact]
		public void FinalizationRetriesFailedShortcutRefreshWhilePreservingPreviousContents()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].StartMenuName = "Tool menu";
			environment.Prepare();
			string menu = Path.Combine(environment.Platform.ProgramsDirectory, "Unreal Toolbox", "Tool menu.lnk");
			byte[] previous = File.ReadAllBytes(menu);
			ToolLaunchRegistrationPlatform platform = environment.Platform;
			ToolLaunchShortcut previousShortcut = platform.ReadShortcut(menu);
			environment.Config.Launchers.Clear();
			environment.Config.Launchers["console"] = new ToolLauncher { StartMenuName = "Tool menu" };
			environment.Prepare();
			IOException failure = new IOException("Interrupted shortcut refresh.");
			environment.Platform = platform with
			{
				WriteShortcut = (file, shortcut) =>
				{
					File.WriteAllText(file, "partial replacement");
					throw failure;
				},
			};
			Assert.Same(failure, Assert.Throws<IOException>(environment.Complete));
			Assert.Equal(previous, File.ReadAllBytes(menu));
			Assert.Equal(previousShortcut, platform.ReadShortcut(menu));
			Assert.Equal(menu, Assert.Single(Directory.EnumerateFiles(Path.GetDirectoryName(menu)!)));
			environment.Platform = platform;
			environment.Complete();
			Assert.NotEqual(previousShortcut, platform.ReadShortcut(menu));
			ManagedToolLaunchRegistration.RemoveOwned(environment.DataDir, LaunchEnvironment.ToolId);
			Assert.False(File.Exists(menu));
		}

		[Fact]
		public void FinalizationRechecksOwnershipAfterWritingShortcutReplacement()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].StartMenuName = "Tool menu";
			environment.Prepare();
			string menu = Path.Combine(environment.Platform.ProgramsDirectory, "Unreal Toolbox", "Tool menu.lnk");
			environment.Config.Launchers.Clear();
			environment.Config.Launchers["console"] = new ToolLauncher { StartMenuName = "Tool menu" };
			environment.Prepare();
			ToolLaunchRegistrationPlatform platform = environment.Platform;
			environment.Platform = platform with
			{
				WriteShortcut = (file, shortcut) =>
				{
					platform.WriteShortcut(file, shortcut);
					File.WriteAllText(menu, "user edit during refresh");
				},
			};
			Assert.Throws<IOException>(environment.Complete);
			Assert.Equal("user edit during refresh", File.ReadAllText(menu));
			Assert.Equal(menu, Assert.Single(Directory.EnumerateFiles(Path.GetDirectoryName(menu)!)));
			ManagedToolLaunchRegistration.RemoveOwned(environment.DataDir, LaunchEnvironment.ToolId);
			Assert.Equal("user edit during refresh", File.ReadAllText(menu));
		}

		[Fact]
		public void PreparationAdoptsCompleteEntriesWithoutOwnershipRecords()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].CommandAlias = "app";
			environment.Config.Launchers["gui"].StartMenuName = "Tool menu";
			environment.Prepare();
			string launcher = ManagedToolLaunchRegistration.GetLauncherPath(environment.DataDir, LaunchEnvironment.ToolId, "gui");
			string alias = Path.Combine(environment.DataDir, "Commands", "app.cmd");
			string menu = Path.Combine(environment.Platform.ProgramsDirectory, "Unreal Toolbox", "Tool menu.lnk");
			byte[] previousAlias = File.ReadAllBytes(alias);
			byte[] previousMenu = File.ReadAllBytes(menu);
			File.Delete(Path.Combine(Path.GetDirectoryName(launcher)!, "Registration.json"));
			Func<string, ToolLaunchShortcut> read = environment.Platform.ReadShortcut;
			environment.Platform = environment.Platform with
			{
				ReadShortcut = file =>
				{
					ToolLaunchShortcut shortcut = read(file);
					return shortcut with { TargetPath = shortcut.TargetPath.ToUpperInvariant(), WorkingDirectory = shortcut.WorkingDirectory.ToUpperInvariant() };
				},
				WriteShortcut = (file, shortcut) => throw new IOException("A complete shortcut must be adopted."),
			};
			environment.Prepare();
			Assert.Equal(previousAlias, File.ReadAllBytes(alias));
			Assert.Equal(previousMenu, File.ReadAllBytes(menu));
			ManagedToolLaunchRegistration.RemoveOwned(environment.DataDir, LaunchEnvironment.ToolId);
			Assert.False(File.Exists(launcher));
			Assert.False(File.Exists(alias));
			Assert.False(File.Exists(menu));
		}

		[Fact]
		public void StartupShortcutPublicationLeavesNoActiveEntryDuringPartialWrite()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].Startup = true;
			environment.Prepare();
			ToolLaunchRegistrationPlatform platform = environment.Platform;
			IOException failure = new IOException("Interrupted Startup shortcut write.");
			environment.Platform = platform with
			{
				WriteShortcut = (file, shortcut) =>
				{
					File.WriteAllText(file, "partial startup shortcut");
					Assert.Empty(Directory.EnumerateFiles(platform.StartupDirectory, "*.lnk"));
					throw failure;
				},
			};
			Assert.Same(failure, Assert.Throws<IOException>(() => ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, null, environment.Platform)));
			Assert.Empty(Directory.EnumerateFiles(platform.StartupDirectory));
			ToolStartupStatus enabled = ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, null, platform);
			Assert.True(enabled.Enabled);
			Assert.Single(Directory.EnumerateFiles(platform.StartupDirectory, "*.lnk"));
			ManagedToolLaunchRegistration.RemoveOwned(environment.DataDir, LaunchEnvironment.ToolId);
			Assert.Empty(Directory.EnumerateFiles(platform.StartupDirectory));
		}

		[Fact(Skip = "Requires Windows native shortcut support.", SkipUnless = nameof(IsWindows))]
		public void NativeShortcutPublicationRoundTripsCreationAndRefreshInIsolatedDirectories()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			MethodInfo readMethod = typeof(ManagedToolLaunchRegistration).GetMethod("ReadShortcut", BindingFlags.NonPublic | BindingFlags.Static)!;
			MethodInfo writeMethod = typeof(ManagedToolLaunchRegistration).GetMethod("WriteShortcut", BindingFlags.NonPublic | BindingFlags.Static)!;
			Func<string, ToolLaunchShortcut> read = readMethod.CreateDelegate<Func<string, ToolLaunchShortcut>>();
			Action<string, ToolLaunchShortcut> write = writeMethod.CreateDelegate<Action<string, ToolLaunchShortcut>>();
			ToolLaunchShortcut? expected = null;
			environment.Platform = environment.Platform with
			{
				ReadShortcut = read,
				WriteShortcut = (file, shortcut) =>
				{
					expected = shortcut;
					write(file, shortcut);
				},
			};
			environment.Config.Launchers!["gui"].StartMenuName = "Tool menu";
			environment.Prepare();
			string menu = Path.Combine(environment.Platform.ProgramsDirectory, "Unreal Toolbox", "Tool menu.lnk");
			ToolLaunchShortcut previous = Assert.IsType<ToolLaunchShortcut>(expected);
			AssertEquivalentShortcut(previous, read(menu));
			environment.Config.Launchers.Clear();
			environment.Config.Launchers["console"] = new ToolLauncher { StartMenuName = "Tool menu" };
			environment.Prepare();
			AssertEquivalentShortcut(previous, read(menu));
			environment.Complete();
			Assert.NotEqual(previous, expected);
			AssertEquivalentShortcut(Assert.IsType<ToolLaunchShortcut>(expected), read(menu));
			Assert.Equal(menu, Assert.Single(Directory.EnumerateFiles(Path.GetDirectoryName(menu)!)));
			ManagedToolLaunchRegistration.RemoveOwned(environment.DataDir, LaunchEnvironment.ToolId);
			Assert.False(File.Exists(menu));
		}

		[Fact(Skip = "Requires Windows native shortcut support.", SkipUnless = nameof(IsWindows))]
		public void NativeShortcutRoundTripsUnicodeTargetArgumentsWorkingDirectoryAndDescription()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			MethodInfo readMethod = typeof(ManagedToolLaunchRegistration).GetMethod("ReadShortcut", BindingFlags.NonPublic | BindingFlags.Static)!;
			MethodInfo writeMethod = typeof(ManagedToolLaunchRegistration).GetMethod("WriteShortcut", BindingFlags.NonPublic | BindingFlags.Static)!;
			Func<string, ToolLaunchShortcut> read = readMethod.CreateDelegate<Func<string, ToolLaunchShortcut>>();
			Action<string, ToolLaunchShortcut> write = writeMethod.CreateDelegate<Action<string, ToolLaunchShortcut>>();
			string target = Path.Combine(environment.Root, "目标文件.txt");
			File.WriteAllText(target, "inert shortcut target");
			string workingDirectory = Directory.CreateDirectory(Path.Combine(environment.Root, "工作目录")).FullName;
			ToolLaunchShortcut shortcut = new ToolLaunchShortcut(target, "--message \"启动 工具\"", workingDirectory, "Unreal Toolbox 启动工具");
			string file = Path.Combine(environment.Root, "启动工具.lnk");
			write(file, shortcut);
			Assert.Equal(shortcut, read(file));
		}

		[Fact]
		public void StartupNeverDefaultsOnAndUpdatesPreserveDisabledOrMissingTriggers()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].Startup = true;
			environment.Prepare();
			Assert.False(ManagedToolLaunchRegistration.GetStartupStatus(environment.DataDir, LaunchEnvironment.ToolId, "gui", environment.Platform).Enabled);
			Assert.Empty(Directory.EnumerateFiles(environment.Platform.StartupDirectory));
			Assert.True(ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, null, environment.Platform).Enabled);
			string trigger = Assert.Single(Directory.EnumerateFiles(environment.Platform.StartupDirectory));
			environment.DisabledStartup.Add(trigger);
			environment.Prepare();
			environment.Complete();
			Assert.False(ManagedToolLaunchRegistration.GetStartupStatus(environment.DataDir, LaunchEnvironment.ToolId, "gui", environment.Platform).Enabled);
			Assert.True(ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, null, environment.Platform).Enabled);
			File.Delete(trigger);
			environment.Prepare();
			environment.Complete();
			Assert.False(File.Exists(trigger));
			Assert.False(ManagedToolLaunchRegistration.GetStartupStatus(environment.DataDir, LaunchEnvironment.ToolId, "gui", environment.Platform).Enabled);
		}

		[Fact]
		public void AdoptedSharedStartupTriggerHasNoSecondPerUserEntryAndRemainsExternallyOwned()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].Startup = true;
			environment.Prepare();
			ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, null, environment.Platform);
			string shared = Path.Combine(environment.Platform.CommonStartupDirectory, "Existing ECA.cmd");
			File.WriteAllText(shared, "externally owned trigger");
			ToolStartupStatus adopted = ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, shared, environment.Platform);
			Assert.True(adopted.Enabled);
			Assert.Equal(shared, adopted.ExternalTrigger);
			Assert.Empty(Directory.EnumerateFiles(environment.Platform.StartupDirectory));
			Assert.False(ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", false, null, environment.Platform).Enabled);
			environment.Complete();
			ManagedToolLaunchRegistration.RemoveOwned(environment.DataDir, LaunchEnvironment.ToolId);
			Assert.Equal("externally owned trigger", File.ReadAllText(shared));
		}

		[Fact]
		public void AdoptionPreservesWindowsDisabledStateUntilExplicitEnable()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].Startup = true;
			environment.Prepare();
			string shared = Path.Combine(environment.Platform.CommonStartupDirectory, "Existing ECA.cmd");
			File.WriteAllText(shared, "ungated legacy startup trigger");
			environment.DisabledStartup.Add(shared);
			ToolStartupStatus adopted = ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, shared, environment.Platform);
			Assert.False(adopted.Enabled);
			Assert.Equal(shared, adopted.ExternalTrigger);
			Assert.Contains(shared, environment.DisabledStartup);
			environment.Prepare();
			environment.Complete();
			Assert.False(ManagedToolLaunchRegistration.GetStartupStatus(environment.DataDir, LaunchEnvironment.ToolId, "gui", environment.Platform).Enabled);
			ToolStartupStatus enabled = ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, null, environment.Platform);
			Assert.True(enabled.Enabled);
			Assert.Equal(shared, enabled.ExternalTrigger);
			Assert.DoesNotContain(shared, environment.DisabledStartup);
			Assert.Equal("ungated legacy startup trigger", File.ReadAllText(shared));
			Assert.Empty(Directory.EnumerateFiles(environment.Platform.StartupDirectory));
		}

		[Fact]
		public void ExplicitDisableStopsRestoredUngatedExternalTriggerWithoutChangingItsFile()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].Startup = true;
			environment.Prepare();
			string shared = Path.Combine(environment.Platform.CommonStartupDirectory, "Existing ECA.cmd");
			File.WriteAllText(shared, "managed gated startup trigger");
			ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, shared, environment.Platform);
			File.WriteAllText(shared, "restored ungated legacy startup trigger");
			ToolStartupStatus disabled = ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", false, null, environment.Platform);
			Assert.False(disabled.Enabled);
			Assert.Equal(shared, disabled.ExternalTrigger);
			Assert.Contains(shared, environment.DisabledStartup);
			Assert.False(environment.Platform.IsStartupEnabled(shared));
			Assert.Equal("restored ungated legacy startup trigger", File.ReadAllText(shared));
			environment.Prepare();
			environment.Complete();
			Assert.False(environment.Platform.IsStartupEnabled(shared));
			Assert.True(ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, null, environment.Platform).Enabled);
			Assert.True(environment.Platform.IsStartupEnabled(shared));
			Assert.Equal("restored ungated legacy startup trigger", File.ReadAllText(shared));
		}

		[Theory(Skip = "Requires Windows user environment registry behavior.", SkipUnless = nameof(IsWindows))]
		[InlineData(RegistryValueKind.String)]
		[InlineData(RegistryValueKind.ExpandString)]
		[InlineData(null)]
		public void WindowsCommandRegistrationPreservesRawUserPathAndValueKind(RegistryValueKind? kind)
		{
			string keyPath = @"Software\UnrealToolbox.UserPathTest-" + Guid.NewGuid().ToString("N");
			try
			{
				using RegistryKey key = Registry.CurrentUser.CreateSubKey(keyPath);
				string originalPath = kind.HasValue ? "%USERPROFILE%\\Existing tools;\"C:\\工具 bin\";;" : String.Empty;
				if (kind.HasValue)
				{
					key.SetValue("Path", originalPath, kind.Value);
				}
				using LaunchEnvironment environment = new LaunchEnvironment();
				environment.Config.Launchers!["gui"].CommandAlias = "app";
				ToolLaunchRegistrationPlatform platform = environment.Platform with
				{
					ReadUserPath = () => ManagedToolLaunchRegistration.ReadUserPath(key),
					WriteUserPath = value => ManagedToolLaunchRegistration.WriteUserPath(key, value),
				};
				ManagedToolLaunchRegistration.Prepare(environment.DataDir, LaunchEnvironment.ToolId, environment.Config.Launchers, environment.CatalogFile, environment.ToolsRoot, platform);
				string expectedPath = originalPath + Path.Combine(environment.DataDir, "Commands");
				Assert.Equal(expectedPath, key.GetValue("Path", null, RegistryValueOptions.DoNotExpandEnvironmentNames));
				Assert.Equal(kind ?? RegistryValueKind.String, key.GetValueKind("Path"));
				ManagedToolLaunchRegistration.Complete(environment.DataDir, LaunchEnvironment.ToolId, environment.Config.Launchers, environment.CatalogFile, environment.ToolsRoot, platform);
				ManagedToolLaunchRegistration.RemoveOwned(environment.DataDir, LaunchEnvironment.ToolId);
				Assert.Equal(expectedPath, key.GetValue("Path", null, RegistryValueOptions.DoNotExpandEnvironmentNames));
				Assert.Equal(kind ?? RegistryValueKind.String, key.GetValueKind("Path"));
			}
			finally
			{
				Registry.CurrentUser.DeleteSubKey(keyPath, throwOnMissingSubKey: false);
			}
		}

		[Theory(Skip = "Requires Windows Startup approval registry behavior.", SkipUnless = nameof(IsWindows))]
		[InlineData((byte)3)]
		[InlineData((byte)7)]
		public void WindowsStartupApprovalPreservesDisabledBytesAndSupportsExplicitDisableEnable(byte disabledFlag)
		{
			string name = "UnrealToolbox.LauncherApprovalTest-" + Guid.NewGuid().ToString("N") + ".lnk";
			using RegistryKey key = Registry.CurrentUser.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\StartupFolder");
			try
			{
				byte[] previous = { disabledFlag, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 91, 92 };
				key.SetValue(name, previous, RegistryValueKind.Binary);
				ManagedToolLaunchRegistration.DisableStartup(name);
				Assert.Equal(previous, Assert.IsType<byte[]>(key.GetValue(name)));
				ManagedToolLaunchRegistration.EnableStartup(name);
				Assert.Null(key.GetValue(name));
				byte[] enabled = { 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 91, 92 };
				key.SetValue(name, enabled, RegistryValueKind.Binary);
				ManagedToolLaunchRegistration.DisableStartup(name);
				byte[] disabled = Assert.IsType<byte[]>(key.GetValue(name));
				Assert.Equal(7, disabled[0]);
				Assert.Equal(enabled[12..], disabled[12..]);
				Assert.True(BitConverter.ToInt64(disabled, 4) > 0);
				ManagedToolLaunchRegistration.EnableStartup(name);
				Assert.Null(key.GetValue(name));
				ManagedToolLaunchRegistration.DisableStartup(name);
				byte[] newlyDisabled = Assert.IsType<byte[]>(key.GetValue(name));
				Assert.Equal(12, newlyDisabled.Length);
				Assert.Equal(3, newlyDisabled[0]);
			}
			finally
			{
				key.DeleteValue(name, throwOnMissingValue: false);
			}
		}

		[Fact]
		public void ExplicitEnableReplacesMissingAdoptedTriggerWithoutUpdateReenablement()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Config.Launchers!["gui"].Startup = true;
			environment.Prepare();
			string shared = Path.Combine(environment.Platform.CommonStartupDirectory, "Existing ECA.cmd");
			File.WriteAllText(shared, "externally owned trigger");
			ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, shared, environment.Platform);
			File.Delete(shared);
			environment.Prepare();
			environment.Complete();
			Assert.Empty(Directory.EnumerateFiles(environment.Platform.StartupDirectory));
			Assert.False(ManagedToolLaunchRegistration.GetStartupStatus(environment.DataDir, LaunchEnvironment.ToolId, "gui", environment.Platform).Enabled);
			Assert.Throws<FileNotFoundException>(() => ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, shared, environment.Platform));
			Assert.False(ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", false, null, environment.Platform).Enabled);
			Assert.Empty(Directory.EnumerateFiles(environment.Platform.StartupDirectory));
			ToolStartupStatus enabled = ManagedToolLaunchRegistration.SetStartup(environment.DataDir, LaunchEnvironment.ToolId, "gui", true, null, environment.Platform);
			Assert.True(enabled.Enabled);
			Assert.Null(enabled.ExternalTrigger);
			string trigger = Assert.Single(Directory.EnumerateFiles(environment.Platform.StartupDirectory));
			File.WriteAllText(trigger, "user replacement");
			ManagedToolLaunchRegistration.RemoveOwned(environment.DataDir, LaunchEnvironment.ToolId);
			Assert.Equal("user replacement", File.ReadAllText(trigger));
		}

		[Theory]
		[InlineData("not-base64")]
		[InlineData("/w==")]
		[InlineData("AA==")]
		public void RawArgumentInputRejectsMalformedEncodingAndNull(string encoded)
		{
			Assert.Throws<ArgumentException>(() => LocalCommands.Parse(new[] { "run", "test", "gui", "--raw-arguments-base64", encoded }));
		}

		[Fact(Skip = "Requires Windows native launch forwarding.", SkipUnless = nameof(IsWindows))]
		public async Task NativeRunPreservesArgvStreamsCallerDirectoryContextExitAndLeaseAsync()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.SetNativeCommand(new[] { "fixed words", "" });
			string[] argv = { "", "two words", "quote\"here", "trailing\\", "工具", "a&b", "!literal!" };
			ProcessStartInfo start = CreateCliStartInfo(environment);
			start.Environment["UNREAL_TOOLBOX_DATA_DIR"] = "ignored-relative-value";
			foreach (string argument in new[] { "tool", "run", LaunchEnvironment.ToolId, "gui", "--data-dir", environment.DataDir, "--" }.Concat(argv))
			{
				start.ArgumentList.Add(argument);
			}
			await AssertNativeChildAsync(start, environment, new[] { "fixed words", "" }.Concat(argv).ToArray());
		}

		[Fact(Skip = "Requires Windows native launch forwarding.", SkipUnless = nameof(IsWindows))]
		public async Task NativeRunPreservesRawWindowsTailAndHostDataDirectoryAsync()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.SetNativeCommand(new[] { "fixed \"quoted\"", "" });
			const string Raw = "\"\" \"two words\" \"a\\\"quote\" \"tail\\\\\" \"工具\"";
			ProcessStartInfo start = CreateCliStartInfo(environment);
			start.Environment["UNREAL_TOOLBOX_DATA_DIR"] = environment.DataDir;
			foreach (string argument in new[] { "tool", "run", LaunchEnvironment.ToolId, "gui", "--raw-arguments-base64", Convert.ToBase64String(Encoding.UTF8.GetBytes(Raw)), "--" })
			{
				start.ArgumentList.Add(argument);
			}
			string nativeRaw = await AssertNativeChildAsync(start, environment, new[] { "fixed \"quoted\"", "", "", "two words", "a\"quote", "tail\\", "工具" });
			Assert.EndsWith(Raw, nativeRaw);
		}

		[Fact(Skip = "Requires Windows native launch forwarding.", SkipUnless = nameof(IsWindows))]
		public async Task ConsoleWrapperForwardsThroughRegisteredCliWithoutGuiAsync()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.SetNativeCommand(new[] { "fixed" });
			string unique = "UnrealToolbox.LauncherTest-" + Guid.NewGuid().ToString("N") + ".exe";
			string keyPath = @"Software\Microsoft\Windows\CurrentVersion\App Paths\" + unique;
			string cliDirectory = Directory.CreateDirectory(Path.Combine(environment.Root, "registered CLI 工具")).FullName;
			foreach (string file in Directory.EnumerateFiles(Path.GetDirectoryName(CliExecutable)!))
			{
				if (Path.GetExtension(file).Equals(".dll", StringComparison.OrdinalIgnoreCase) || Path.GetFileName(file).StartsWith("UnrealToolbox.Cli.", StringComparison.OrdinalIgnoreCase))
				{
					File.Copy(file, Path.Combine(cliDirectory, Path.GetFileName(file)));
				}
			}
			try
			{
				string bootstrap = Path.Combine(environment.DataDir, "Launchers", LaunchEnvironment.ToolId, "LauncherBootstrap.ps1");
				File.WriteAllText(bootstrap, ManagedToolLaunchRegistration.CreateBootstrap(LaunchEnvironment.ToolId).Replace("UnrealToolbox.Cli.exe", unique, StringComparison.Ordinal), new UTF8Encoding(false));
				string wrapper = ManagedToolLaunchRegistration.GetLauncherPath(environment.DataDir, LaunchEnvironment.ToolId, "gui");
				foreach (string location in new[] { "CLI before move 工具", "CLI after move 工具" })
				{
					string relocated = Path.Combine(environment.Root, location);
					Directory.Move(cliDirectory, relocated);
					cliDirectory = relocated;
					string executable = Path.Combine(cliDirectory, "UnrealToolbox.Cli.exe");
					using (RegistryKey key = Registry.CurrentUser.CreateSubKey(keyPath))
					{
						key.SetValue("", executable);
					}
					ProcessStartInfo start = CreateCliStartInfo(environment);
					start.FileName = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "cmd.exe");
					start.Arguments = "/d /s /c \"\"" + wrapper + "\" \"two words\" \"\" \"trailing\\\\\" \"工具\" \"a&b\" \"!literal!\"\"";
					await AssertNativeChildAsync(start, environment, new[] { "fixed", "two words", "", "trailing\\", "工具", "a&b", "!literal!" }, executable);
				}
			}
			finally
			{
				Registry.CurrentUser.DeleteSubKey(keyPath, throwOnMissingSubKey: false);
			}
		}

		[Fact]
		public async Task ResolveWorksUnderHostMutationLeaseAndEmitsOnlyCommittedSelectionAsync()
		{
			using LaunchEnvironment environment = new LaunchEnvironment();
			environment.Prepare();
			using IDisposable mutation = Assert.IsAssignableFrom<IDisposable>(ToolLaunchLease.TryAcquireMutation(environment.DataDir, LaunchEnvironment.ToolId));
			using StringWriter output = new StringWriter();
			int exitCode = await CliProgram.RunToolAsync(new[] { "resolve", LaunchEnvironment.ToolId, "gui", "--data-dir", environment.DataDir }, output: output);
			Assert.Equal(0, exitCode);
			using JsonDocument json = JsonDocument.Parse(output.ToString());
			Assert.Equal(1, json.RootElement.GetProperty("schema").GetInt32());
			Assert.Equal(LaunchEnvironment.ToolId, json.RootElement.GetProperty("toolId").GetString());
			Assert.Equal("gui", json.RootElement.GetProperty("launcherId").GetString());
			Assert.Equal(LaunchEnvironment.DeploymentId, json.RootElement.GetProperty("deploymentId").GetString());
			Assert.Equal(environment.DeploymentDirectory, json.RootElement.GetProperty("directory").GetString());
		}

		static string CliExecutable => Path.ChangeExtension(typeof(CliProgram).Assembly.Location, ".exe");
		static string ChildExecutable => Path.Combine(AppContext.BaseDirectory, "LauncherFixtures", "Child", "UnrealToolbox.LauncherTestChild.exe");

		static ProcessStartInfo CreateCliStartInfo(LaunchEnvironment environment)
			=> new ProcessStartInfo(CliExecutable)
			{
				UseShellExecute = false,
				CreateNoWindow = true,
				RedirectStandardInput = true,
				RedirectStandardOutput = true,
				RedirectStandardError = true,
				WorkingDirectory = environment.Root,
			};

		static async Task<string> AssertNativeChildAsync(ProcessStartInfo start, LaunchEnvironment environment, string[] expectedArguments, string? cliExecutable = null)
		{
			using Process process = Process.Start(start) ?? throw new InvalidOperationException("Native launcher test did not start.");
			try
			{
				Task<string> errors = process.StandardError.ReadToEndAsync();
				string? first = await process.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(20));
				if (first == null)
				{
					await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(20));
					Assert.Fail("No child report. Exit " + process.ExitCode + ": " + await errors);
				}
				using JsonDocument report = JsonDocument.Parse(first!);
				Assert.Equal(expectedArguments, report.RootElement.GetProperty("arguments").EnumerateArray().Select(argument => argument.GetString()).ToArray());
				Assert.Equal(environment.Root, report.RootElement.GetProperty("directory").GetString());
				Assert.Equal(environment.DataDir, report.RootElement.GetProperty("dataDir").GetString());
				Assert.Equal(cliExecutable ?? CliExecutable, report.RootElement.GetProperty("cli").GetString());
				Assert.Null(ToolLaunchLease.TryAcquireMutation(environment.DataDir, LaunchEnvironment.ToolId));
				await process.StandardInput.WriteLineAsync("caller stdin");
				process.StandardInput.Close();
				string output = await process.StandardOutput.ReadToEndAsync();
				await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(20));
				Assert.Equal(37, process.ExitCode);
				Assert.Equal("input:caller stdin" + Environment.NewLine, output);
				Assert.Equal("launcher-child-stderr" + Environment.NewLine, await errors);
				using IDisposable released = Assert.IsAssignableFrom<IDisposable>(ToolLaunchLease.TryAcquireMutation(environment.DataDir, LaunchEnvironment.ToolId));
				return report.RootElement.GetProperty("raw").GetString()!;
			}
			finally
			{
				if (!process.HasExited)
				{
					process.Kill(entireProcessTree: true);
					await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
				}
			}
		}

		static void AssertEquivalentShortcut(ToolLaunchShortcut expected, ToolLaunchShortcut actual)
		{
			Assert.Equal(expected.TargetPath, actual.TargetPath, ignoreCase: true);
			Assert.Equal(expected.WorkingDirectory, actual.WorkingDirectory, ignoreCase: true);
			Assert.Equal(expected.Arguments, actual.Arguments);
			Assert.Equal(expected.Description, actual.Description);
		}

		sealed class LaunchEnvironment : IDisposable
		{
			internal const string ToolId = "launcher-test";
			internal const string DeploymentId = "000000000000000000000001";
			internal string Root { get; } = Path.Combine(TestDirectories.GetTempPath(), "Toolbox launch 工具 " + Guid.NewGuid().ToString("N"));
			internal string DataDir { get; }
			internal string ToolsRoot { get; }
			internal string CatalogFile { get; }
			internal string DeploymentDirectory { get; }
			internal string OwnershipMarker => Path.Combine(ToolsRoot, ToolId, ".unrealtoolbox-owned");
			internal ToolConfig Config { get; } = new ToolConfig
			{
				Launchers = new Dictionary<string, ToolLauncher> { ["gui"] = new ToolLauncher { Command = new ToolCommand { FileName = "App.exe" } } },
			};
			internal ToolLaunchRegistrationPlatform Platform { get; set; }
			internal HashSet<string> DisabledStartup { get; } = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			string _userPath = String.Empty;

			internal LaunchEnvironment()
			{
				DataDir = Path.Combine(Root, "custom data");
				ToolsRoot = Path.Combine(Root, "custom managed root");
				CatalogFile = Path.Combine(Root, "primary", "Tools.json");
				DeploymentDirectory = Path.Combine(ToolsRoot, ToolId, DeploymentId);
				Directory.CreateDirectory(DeploymentDirectory);
				File.WriteAllText(OwnershipMarker, ToolId, new UTF8Encoding(false));
				string programs = Directory.CreateDirectory(Path.Combine(Root, "Programs")).FullName;
				string startup = Directory.CreateDirectory(Path.Combine(Root, "Startup")).FullName;
				string common = Directory.CreateDirectory(Path.Combine(Root, "Shared Startup")).FullName;
				Platform = new ToolLaunchRegistrationPlatform(programs, startup, common,
					() => _userPath, value => _userPath = value,
					file => JsonSerializer.Deserialize<ToolLaunchShortcut>(File.ReadAllBytes(file))!,
					(file, shortcut) => File.WriteAllBytes(file, JsonSerializer.SerializeToUtf8Bytes(shortcut)),
					file => File.Exists(file) && !DisabledStartup.Contains(file), file => DisabledStartup.Remove(file), file => DisabledStartup.Add(file));
				WriteCatalog();
				SaveManifest();
			}

			internal void Prepare()
			{
				SaveManifest();
				ManagedToolLaunchRegistration.Prepare(DataDir, ToolId, Config.Launchers, CatalogFile, Path.Combine(Root, "unused default root"), Platform);
			}

			internal void Complete()
				=> ManagedToolLaunchRegistration.Complete(DataDir, ToolId, Config.Launchers, CatalogFile, Path.Combine(Root, "unused default root"), Platform);

			internal void SaveManifest()
				=> File.WriteAllBytes(Path.Combine(DeploymentDirectory, "Toolbox.json"), JsonSerializer.SerializeToUtf8Bytes(Config, ToolManifestJson.SerializerOptions));

			internal void SetNativeCommand(string[] fixedArguments)
			{
				Assert.True(File.Exists(ChildExecutable), "The native launcher fixture was not copied by the test build.");
				Config.Launchers!["gui"].Command = new ToolCommand { FileName = ChildExecutable, Arguments = fixedArguments.ToList() };
				Prepare();
			}

			internal void WriteCatalog(bool current = true, bool toolOwned = false)
			{
				Directory.CreateDirectory(Path.GetDirectoryName(CatalogFile)!);
				File.WriteAllText(CatalogFile, JsonSerializer.Serialize(new
				{
					items = new[]
					{
						new
						{
							id = ToolId,
							current = current ? new { id = DeploymentId, version = "1" } : null,
							managedToolsRoot = ToolsRoot,
							toolOwned = toolOwned ? new { descriptor = new { } } : null,
							pending = new { id = "000000000000000000000002" },
						},
					},
				}));
			}

			public void Dispose() => Directory.Delete(Root, recursive: true);
		}
	}
}
