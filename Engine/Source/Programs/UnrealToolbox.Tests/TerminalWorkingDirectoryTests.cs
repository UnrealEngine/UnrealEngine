// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.LogicalTree;
using EpicGames.Core;
using Xunit;
using TerminalTestItem = UnrealToolbox.Tests.ToolsWindowItemViewModelTests.FakeCatalogItem;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class TerminalWorkingDirectoryTests : IDisposable
	{
		readonly DirectoryInfo _root = Directory.CreateTempSubdirectory("UnrealToolbox-TerminalDirectory-");
		readonly FileReference _settingsFile;

		public TerminalWorkingDirectoryTests()
		{
			_settingsFile = new FileReference(Path.Combine(_root.FullName, "ToolLaunchSettings.json"));
		}

		public void Dispose() => _root.Delete(recursive: true);

		string CreateDirectory(string name) => Directory.CreateDirectory(Path.Combine(_root.FullName, name)).FullName;

		[AvaloniaFact]
		public async Task TerminalDirectoryRestoresAcceptedLaunchAfterSettingsReload()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			TerminalTestItem item = ToolsWindowItemViewModelTests.CreateTerminalItem();
			ToolLaunchSettingsService settings = new ToolLaunchSettingsService(_settingsFile);
			string directory = CreateDirectory("chosen");
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item, launchSettings: settings);
			viewModel.WorkingDirectory = directory;
			await viewModel.ValidationTask;
			Assert.False(File.Exists(_settingsFile.FullName));

			Assert.True(await viewModel.TryLaunchAsync());
			Assert.Equal(directory, item.TerminalDirectory);
			Assert.Null(viewModel.Error);
			Assert.Null(settings.GetSelectedProfile(item.Id));
			Assert.False(await viewModel.TryLaunchAsync());
			Assert.Equal(1, item.TerminalCalls);

			using TerminalLaunchViewModel reopened = new TerminalLaunchViewModel(item, launchSettings: new ToolLaunchSettingsService(_settingsFile));
			Assert.Equal(directory, reopened.WorkingDirectory);
			await reopened.ValidationTask;
			Assert.True(reopened.CanLaunch);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task TerminalDirectoryCancelOrRejectedHandoffDoesNotReplaceSavedFolder(bool attemptLaunch)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			TerminalTestItem item = ToolsWindowItemViewModelTests.CreateTerminalItem();
			ToolLaunchSettingsService settings = new ToolLaunchSettingsService(_settingsFile);
			string savedDirectory = CreateDirectory("saved");
			settings.SetTerminalWorkingDirectory(item.Id, item.Profiles[0], item.Profiles, savedDirectory);
			string before = File.ReadAllText(_settingsFile.FullName);
			using (TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item, launchSettings: settings))
			{
				viewModel.WorkingDirectory = CreateDirectory("temporary");
				await viewModel.ValidationTask;
				if (attemptLaunch)
				{
					item.TerminalResult = new TerminalLaunchResult(false, "Helper did not start");
					Assert.False(await viewModel.TryLaunchAsync());
					Assert.Equal("Helper did not start", viewModel.Error);
				}
			}

			Assert.Equal(attemptLaunch ? 1 : 0, item.TerminalCalls);
			Assert.Equal(before, File.ReadAllText(_settingsFile.FullName));
			using TerminalLaunchViewModel reopened = new TerminalLaunchViewModel(item, launchSettings: new ToolLaunchSettingsService(_settingsFile));
			Assert.Equal(savedDirectory, reopened.WorkingDirectory);
		}

		[AvaloniaFact]
		public async Task TerminalDirectorySwitchingProfilesKeepsDraftAndSavedFoldersSeparate()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			TerminalTestItem item = ToolsWindowItemViewModelTests.CreateTerminalItem();
			ToolLaunchProfile first = item.Profiles[0];
			ToolLaunchProfile second = first with
			{
				Name = "Second",
				Id = first.Id with { ToolDefinedIndex = 1 },
				Command = new ToolCommand { FileName = "other.exe", LaunchHelper = "terminal" }
			};
			item.Profiles = new[] { first, second };
			ToolLaunchSettingsService settings = new ToolLaunchSettingsService(_settingsFile);
			string firstSaved = CreateDirectory("first");
			string secondSaved = CreateDirectory("second");
			string firstDraft = CreateDirectory("first-draft");
			string secondDraft = CreateDirectory("second-draft");
			settings.SetTerminalWorkingDirectory(item.Id, first, item.Profiles, firstSaved);
			settings.SetTerminalWorkingDirectory(item.Id, second, item.Profiles, secondSaved);
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item, launchSettings: settings);
			Assert.Null(viewModel.SelectedProfile);
			viewModel.SelectedProfile = first;
			Assert.Equal(firstSaved, viewModel.WorkingDirectory);
			viewModel.WorkingDirectory = firstDraft;
			viewModel.SelectedProfile = second;
			Assert.Equal(secondSaved, viewModel.WorkingDirectory);
			viewModel.WorkingDirectory = secondDraft;
			viewModel.SelectedProfile = first;
			Assert.Equal(firstDraft, viewModel.WorkingDirectory);
			viewModel.SelectedProfile = second;
			Assert.Equal(secondDraft, viewModel.WorkingDirectory);
			await viewModel.ValidationTask;
			Assert.True(await viewModel.TryLaunchAsync());

			Assert.Equal(firstSaved, settings.GetTerminalWorkingDirectory(item.Id, first, item.Profiles));
			Assert.Equal(secondDraft, settings.GetTerminalWorkingDirectory(item.Id, second, item.Profiles));
			Assert.Null(settings.GetSelectedProfile(item.Id));
		}

		[AvaloniaFact]
		public async Task TerminalDirectoryManifestFixedFolderAlwaysWinsWithoutReplacingPreference()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			string fixedDirectory = CreateDirectory("fixed");
			string rememberedDirectory = CreateDirectory("remembered");
			TerminalTestItem item = ToolsWindowItemViewModelTests.CreateTerminalItem(workingDirectory: fixedDirectory);
			ToolLaunchSettingsService settings = new ToolLaunchSettingsService(_settingsFile);
			settings.SetTerminalWorkingDirectory(item.Id, item.Profiles[0], item.Profiles, rememberedDirectory);
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item, launchSettings: settings);
			Assert.True(viewModel.IsDirectoryFixed);
			viewModel.WorkingDirectory = rememberedDirectory;
			Assert.Equal(fixedDirectory, viewModel.WorkingDirectory);
			await viewModel.ValidationTask;
			Assert.True(await viewModel.TryLaunchAsync());

			Assert.Equal(fixedDirectory, item.TerminalDirectory);
			Assert.Equal(rememberedDirectory, settings.GetTerminalWorkingDirectory(item.Id, item.Profiles[0], item.Profiles));
		}

		[AvaloniaFact]
		public async Task TerminalDirectoryMissingSavedFolderDoesNotFallBackOrLaunchElsewhere()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			TerminalTestItem item = ToolsWindowItemViewModelTests.CreateTerminalItem();
			ToolLaunchSettingsService settings = new ToolLaunchSettingsService(_settingsFile);
			string missingDirectory = Path.Combine(_root.FullName, "missing");
			settings.SetTerminalWorkingDirectory(item.Id, item.Profiles[0], item.Profiles, missingDirectory);
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item, launchSettings: settings);
			Assert.Equal(missingDirectory, viewModel.WorkingDirectory);
			await viewModel.ValidationTask;
			Assert.False(viewModel.CanLaunch);
			Assert.False(await viewModel.TryLaunchAsync());
			Assert.Equal(0, item.TerminalCalls);
			viewModel.WorkingDirectory = CreateDirectory("replacement");
			await viewModel.ValidationTask;
			Assert.True(await viewModel.TryLaunchAsync());
			Assert.Equal(viewModel.WorkingDirectory, settings.GetTerminalWorkingDirectory(item.Id, item.Profiles[0], item.Profiles));
		}

		[AvaloniaFact]
		public async Task TerminalDirectorySaveFailureReportsOpenedTerminalAndPreventsDuplicateHandoff()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			TerminalTestItem item = ToolsWindowItemViewModelTests.CreateTerminalItem();
			ToolLaunchSettingsService settings = new ToolLaunchSettingsService(_settingsFile);
			string savedDirectory = CreateDirectory("saved");
			settings.SetTerminalWorkingDirectory(item.Id, item.Profiles[0], item.Profiles, savedDirectory);
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item, launchSettings: settings);
			viewModel.WorkingDirectory = CreateDirectory("new");
			await viewModel.ValidationTask;
			Directory.CreateDirectory(_settingsFile.FullName + ".incoming");

			Assert.True(await viewModel.TryLaunchAsync());
			Assert.Contains("terminal was opened", viewModel.Error);
			Assert.Contains("could not be saved", viewModel.Error);
			Assert.False(viewModel.CanLaunch);
			viewModel.WorkingDirectory = savedDirectory;
			Assert.False(await viewModel.TryLaunchAsync());
			Assert.Equal(1, item.TerminalCalls);
			Assert.Equal(savedDirectory, new ToolLaunchSettingsService(_settingsFile).GetTerminalWorkingDirectory(item.Id, item.Profiles[0], item.Profiles));
		}

		[AvaloniaFact]
		public async Task TerminalDirectoryUnreadableSettingsRequireExplicitFolderInsteadOfImplicitDefault()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			File.WriteAllText(_settingsFile.FullName, "{ malformed");
			TerminalTestItem item = ToolsWindowItemViewModelTests.CreateTerminalItem();
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item, launchSettings: new ToolLaunchSettingsService(_settingsFile));
			Assert.Empty(viewModel.WorkingDirectory);
			Assert.Contains("could not be read", viewModel.Error);
			Assert.False(await viewModel.TryLaunchAsync());
			Assert.Equal(0, item.TerminalCalls);
			Assert.Equal("{ malformed", File.ReadAllText(_settingsFile.FullName));
		}

		[AvaloniaFact]
		public async Task TerminalDirectoryDialogDisposalBeforeShowCancelsPendingValidation()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			TerminalTestItem item = ToolsWindowItemViewModelTests.CreateTerminalItem();
			using TerminalLaunchDialog dialog = new TerminalLaunchDialog(item, launchSettings: new ToolLaunchSettingsService(_settingsFile));
			TerminalLaunchViewModel viewModel = Assert.IsType<TerminalLaunchViewModel>(dialog.DataContext);
			Task validation = viewModel.ValidationTask;
			dialog.Dispose();
			await validation;
			Assert.False(viewModel.CanLaunch);
			Assert.False(viewModel.IsValidating);
			Assert.False(await viewModel.TryLaunchAsync());
			Assert.Equal(0, item.TerminalCalls);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task TerminalDialogHandoffKeepsItsChoiceAndCannotBeCanceledOrDuplicated(bool accepted)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			TerminalTestItem item = ToolsWindowItemViewModelTests.CreateTerminalItem();
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<TerminalLaunchResult> completed = new TaskCompletionSource<TerminalLaunchResult>(TaskCreationOptions.RunContinuationsAsynchronously);
			item.TerminalLaunchHandler = (_, _) =>
			{
				started.TrySetResult();
				return completed.Task.GetAwaiter().GetResult();
			};
			Window owner = new Window();
			using TerminalLaunchDialog dialog = new TerminalLaunchDialog(item);
			owner.Show();
			dialog.Show(owner);
			TerminalLaunchViewModel viewModel = Assert.IsType<TerminalLaunchViewModel>(dialog.DataContext);
			viewModel.WorkingDirectory = CreateDirectory("chosen");
			await viewModel.ValidationTask;
			ToolLaunchProfile selected = Assert.Single(viewModel.Profiles);
			string directory = viewModel.WorkingDirectory;
			Task<bool> launch = viewModel.TryLaunchAsync();
			Task<bool>? duplicate = null;
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.False(viewModel.CanLaunch);
				Assert.False(viewModel.CanChooseDirectory);
				Assert.False(Assert.Single(dialog.GetLogicalDescendants().OfType<ComboBox>()).IsEnabled);
				Assert.False(Assert.Single(dialog.GetLogicalDescendants().OfType<Button>(), button => Equals(button.Content, "Cancel")).IsEnabled);
				viewModel.WorkingDirectory = CreateDirectory("other");
				viewModel.SelectedProfile = null;
				Assert.Equal(directory, viewModel.WorkingDirectory);
				Assert.Same(selected, viewModel.SelectedProfile);
				await viewModel.ValidationTask;
				duplicate = viewModel.TryLaunchAsync();
				Assert.True(duplicate.IsCompleted);
				Assert.False(await duplicate);
				dialog.Close();
				Assert.True(dialog.IsVisible);
				completed.SetResult(new TerminalLaunchResult(accepted, accepted ? null : "Helper did not start"));
				Assert.Equal(accepted, await launch);
				Assert.Equal(1, item.TerminalCalls);
				Assert.Equal(selected.Id, item.TerminalProfile);
				Assert.Equal(directory, item.TerminalDirectory);
			}
			finally
			{
				completed.TrySetResult(new TerminalLaunchResult(false, "Test cleanup"));
				await launch;
				if (duplicate != null)
				{
					await duplicate;
				}
				dialog.Close();
				owner.Close();
			}
		}
	}
}
