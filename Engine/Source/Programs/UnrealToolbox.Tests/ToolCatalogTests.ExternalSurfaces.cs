// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using CommunityToolkit.Mvvm.Input;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ExternalTerminalDialogRetainsDirectoryAndUnchangedCommandAcrossMetadataRefresh(bool fixedDirectory)
		{
			SynchronizationContext.SetSynchronizationContext(_previousSyncContext);
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			string applicationDirectory = Path.GetDirectoryName(descriptor.ExternalInstallation!.ExecutablePath)!;
			string chosenDirectory = Directory.CreateDirectory(Path.Combine(_tempRoot.FullName, "chosen directory")).FullName;
			descriptor.RunCommand!.WorkingDirectory = fixedDirectory ? "." : null;
			OwnerOperationRunner runner = new OwnerOperationRunner();
			ToolLaunchSettingsService settings = new ToolLaunchSettingsService(FileReference.Combine(_tempRoot, "ExternalTerminalSettings.json"));
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner, launchSettings: settings);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			string helper = Path.Combine(AppContext.BaseDirectory, "cli", "UnrealToolbox.Cli.exe");
			Directory.CreateDirectory(Path.GetDirectoryName(helper)!);
			bool createdHelper = !File.Exists(helper);
			if (createdHelper)
			{
				using FileStream fixture = new FileStream(helper, FileMode.CreateNew);
			}
			try
			{
				using TerminalLaunchViewModel dialog = new TerminalLaunchViewModel(item, launchSettings: settings);
				if (!fixedDirectory)
				{
					dialog.WorkingDirectory = chosenDirectory;
				}
				await dialog.ValidationTask;
				Assert.True(dialog.CanLaunch, dialog.Error);
				descriptor.Revision = "metadata-refresh";
				descriptor.Description = "Only catalog text changed.";
				ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
				Assert.True(await dialog.TryLaunchAsync(), dialog.Error);
				DetachedLaunch launch = Assert.IsType<DetachedLaunch>(Assert.Single(runner.Detached));
				TerminalLaunchCommand request = TerminalLaunchCommand.Parse(launch.Arguments.Skip(1).ToArray());
				Assert.Equal(descriptor.ExternalInstallation.ExecutablePath, request.Executable);
				Assert.Equal(fixedDirectory ? applicationDirectory : chosenDirectory, request.WorkingDirectory);
				Assert.Null(item.Current);
				Assert.False(await dialog.TryLaunchAsync());
				using TerminalLaunchViewModel reopened = new TerminalLaunchViewModel(item, launchSettings: settings);
				Assert.Equal(fixedDirectory ? applicationDirectory : chosenDirectory, Path.GetFullPath(reopened.WorkingDirectory));
			}
			finally
			{
				if (createdHelper)
				{
					File.Delete(helper);
				}
			}
		}

		[AvaloniaTheory]
		[InlineData("command")]
		[InlineData("application")]
		[InlineData("target")]
		public async Task ExternalTerminalDialogRejectsChangesToItsLaunchSnapshot(string change)
		{
			SynchronizationContext.SetSynchronizationContext(_previousSyncContext);
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			string variable = "TOOLBOX_EXTERNAL_DIALOG_" + Guid.NewGuid().ToString("N");
			string first = Directory.CreateDirectory(Path.Combine(_tempRoot.FullName, "first target")).FullName;
			string second = Directory.CreateDirectory(Path.Combine(_tempRoot.FullName, "second target")).FullName;
			File.WriteAllText(Path.Combine(first, "action.exe"), "first");
			File.WriteAllText(Path.Combine(second, "action.exe"), "second");
			Environment.SetEnvironmentVariable(variable, first);
			try
			{
				if (change == "target")
				{
					descriptor.RunCommand = new ToolCommand { Children = new List<ToolCommand> { new ToolCommand { FileName = "%" + variable + "%\\action.exe" } } };
				}
				OwnerOperationRunner runner = new OwnerOperationRunner();
				await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
				ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
				await item.RefreshStatusAsync(CancellationToken.None);
				catalog.UpdateMainThread();
				using TerminalLaunchViewModel dialog = new TerminalLaunchViewModel(item);
				await dialog.ValidationTask;
				Assert.True(dialog.CanLaunch, dialog.Error);
				if (change == "command")
				{
					descriptor.RunCommand!.Arguments = new List<string> { "changed" };
				}
				else if (change == "application")
				{
					descriptor.ExternalInstallation!.ExecutablePath = Path.Combine(second, "action.exe");
					descriptor.RunCommand!.FileName = descriptor.ExternalInstallation.ExecutablePath;
				}
				else
				{
					Environment.SetEnvironmentVariable(variable, second);
				}
				ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
				// A changed executable discards earlier evidence; observe it so only the snapshot check can reject the launch.
				await item.RefreshStatusAsync(CancellationToken.None);
				catalog.UpdateMainThread();
				Assert.False(await dialog.TryLaunchAsync());
				Assert.Contains("changed", dialog.Error);
				Assert.Empty(runner.Detached);
			}
			finally
			{
				Environment.SetEnvironmentVariable(variable, null);
			}
		}

		[AvaloniaFact]
		public async Task ExternalTrayProjectsAndRevalidatesProfileAndPopupActionsWithoutManagedCurrent()
		{
			SynchronizationContext.SetSynchronizationContext(_previousSyncContext);
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			descriptor.PopupMenu = new ToolMenuItem { Label = "Owner action", Command = new ToolCommand { FileName = descriptor.ExternalInstallation!.ExecutablePath } };
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), catalog, runner, NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();
			plugin.PopulateContextMenu(menu);
			NativeMenuItem profile = Assert.Single(menu.Items.OfType<NativeMenuItem>(), entry => entry.Header == item.Name);
			NativeMenuItem popup = Assert.Single(menu.Items.OfType<NativeMenuItem>(), entry => entry.Header == "Owner action");
			profile.Command!.Execute(null);
			IAsyncRelayCommand action = Assert.IsAssignableFrom<IAsyncRelayCommand>(popup.Command);
			await action.ExecuteAsync(null);
			Assert.Equal(2, runner.Detached.Count);
			Assert.All(runner.Detached, launch => Assert.Equal(descriptor.ExternalInstallation.ExecutablePath, Assert.IsType<DetachedLaunch>(launch).Executable));
			descriptor.RunCommand!.Arguments = new List<string> { "changed" };
			descriptor.PopupMenu.Command!.Arguments = new List<string> { "changed" };
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			profile.Command.Execute(null);
			await action.ExecuteAsync(null);
			Assert.Equal(2, runner.Detached.Count);
			Assert.Null(item.Current);
		}
	}
}
