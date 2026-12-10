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
using Avalonia.Threading;
using Avalonia.VisualTree;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class ManagedToolInstallDialogTests : IDisposable
	{
		readonly string _tempRoot = Path.Combine(
			TestDirectories.GetTempPath(),
			"UnrealToolbox.Tests",
			nameof(ManagedToolInstallDialogTests),
			Guid.NewGuid().ToString("N"));

		public ManagedToolInstallDialogTests()
		{
			Directory.CreateDirectory(_tempRoot);
		}

		public void Dispose()
		{
			try
			{
				Directory.Delete(_tempRoot, recursive: true);
			}
			catch (IOException)
			{
			}
			catch (UnauthorizedAccessException)
			{
			}
		}

		[AvaloniaFact]
		public async Task PickerCancellationKeepsTheCurrentRoot()
		{
			string initialRoot = CreateRoot("initial");
			ManagedToolInstallDialogViewModel viewModel = new ManagedToolInstallDialogViewModel(CreateItem(), initialRoot);

			await BrowseAsync(viewModel, (_, _) => Task.FromResult<string?>(null));

			Assert.Equal(initialRoot, viewModel.ManagedToolsRoot);
			Assert.True(viewModel.CanInstall);
		}

		[AvaloniaFact]
		public async Task PickerTaskCancellationKeepsTheCurrentRootWithoutError()
		{
			string initialRoot = CreateRoot("initial");
			ManagedToolInstallDialogViewModel viewModel = new ManagedToolInstallDialogViewModel(CreateItem(), initialRoot);

			await BrowseAsync(viewModel, (_, _) => throw new OperationCanceledException());

			Assert.Equal(initialRoot, viewModel.ManagedToolsRoot);
			Assert.True(viewModel.CanInstall);
			Assert.False(viewModel.HasValidationError);
		}

		[AvaloniaFact]
		public async Task PickerFailureShowsErrorAndKeepsTheCurrentRoot()
		{
			string initialRoot = CreateRoot("initial");
			ManagedToolInstallDialogViewModel viewModel = new ManagedToolInstallDialogViewModel(CreateItem(), initialRoot);

			await BrowseAsync(viewModel, (_, _) => throw new IOException("picker failed"));

			Assert.Equal(initialRoot, viewModel.ManagedToolsRoot);
			Assert.True(viewModel.HasValidationError);
		}

		[AvaloniaFact]
		public async Task InvalidPickerSelectionCannotInstall()
		{
			ManagedToolInstallDialogViewModel viewModel = new ManagedToolInstallDialogViewModel(CreateItem(), CreateRoot("initial"));

			await BrowseAsync(viewModel, (_, _) => Task.FromResult<string?>("relative-root"));

			Assert.False(viewModel.CanInstall);
			Assert.True(viewModel.HasValidationError);
		}

		[AvaloniaFact]
		public async Task InstallRequestUsesTheValidatedNormalizedRoot()
		{
			string selectedRoot = CreateRoot("selected");
			string normalizedRoot = CreateRoot("normalized");
			ManagedToolInstallDialogViewModel viewModel = new ManagedToolInstallDialogViewModel(
				CreateItem(),
				selectedRoot,
				validateRoot: (_, _) => (true, normalizedRoot, null));
			await viewModel.InitializationTask;

			ManagedToolInstallRequest request = Assert.IsType<ManagedToolInstallRequest>(viewModel.CreateInstallRequest());

			Assert.Equal(normalizedRoot, request.ManagedToolsRoot);
		}

		[AvaloniaFact]
		public async Task LatestRootValidationWinsAndDisablesInstallWhilePending()
		{
			string initialRoot = CreateRoot("initial");
			string firstRoot = CreateRoot("first");
			string secondRoot = CreateRoot("second");
			TaskCompletionSource firstValidationEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstValidation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			(bool IsValid, string NormalizedRoot, string? Error) ValidateRoot(string selectedRoot, ToolId _)
			{
				if (String.Equals(selectedRoot, firstRoot, StringComparison.Ordinal))
				{
					firstValidationEntered.TrySetResult();
					releaseFirstValidation.Task.GetAwaiter().GetResult();
				}
				return (true, selectedRoot, null);
			}

			ManagedToolInstallDialogViewModel viewModel = new ManagedToolInstallDialogViewModel(CreateItem(), initialRoot, validateRoot: ValidateRoot);
			await viewModel.InitializationTask;

			Window owner = new Window();
			try
			{
				Task firstBrowse = viewModel.BrowseAsync(owner, (_, _) => Task.FromResult<string?>(firstRoot));
				await firstValidationEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.False(viewModel.CanInstall);

				Task secondBrowse = viewModel.BrowseAsync(owner, (_, _) => Task.FromResult<string?>(secondRoot));
				await secondBrowse;
				releaseFirstValidation.TrySetResult();
				await firstBrowse;
			}
			finally
			{
				releaseFirstValidation.TrySetResult();
				owner.Close();
			}

			Assert.Equal(secondRoot, viewModel.ManagedToolsRoot);
			Assert.True(viewModel.CanInstall);
			Assert.False(viewModel.HasValidationError);
		}

		[AvaloniaFact]
		public async Task BackgroundValidationPublishesObservableStateOnUiThread()
		{
			string initialRoot = CreateRoot("initial");
			string globalRoot = CreateRoot("global");
			TaskCompletionSource releaseValidation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ManagedToolInstallDialogViewModel viewModel = await Task.Run(() => new ManagedToolInstallDialogViewModel(
				CreateItem(),
				initialRoot,
				globalRoot,
				validateRoot: (selectedRoot, _) =>
				{
					releaseValidation.Task.GetAwaiter().GetResult();
					return (true, selectedRoot, null);
				}));
			bool? completionPublishedOnUiThread = null;
			bool? preValidationPublishedOnUiThread = null;
			viewModel.PropertyChanged += (_, args) =>
			{
				if (args.PropertyName == nameof(viewModel.CanInstall))
				{
					if (viewModel.CanInstall)
					{
						completionPublishedOnUiThread = Dispatcher.UIThread.CheckAccess();
					}
					else
					{
						preValidationPublishedOnUiThread = Dispatcher.UIThread.CheckAccess();
					}
				}
			};

			releaseValidation.TrySetResult();
			await viewModel.InitializationTask;

			Assert.True(completionPublishedOnUiThread);

			await Task.Run(viewModel.UseGlobalFolderAsync);

			Assert.True(preValidationPublishedOnUiThread);
			Assert.True(completionPublishedOnUiThread);
		}

		[AvaloniaFact]
		public async Task FailureStatePublishesObservableStateOnUiThread()
		{
			ManagedToolInstallDialogViewModel pickerViewModel = new ManagedToolInstallDialogViewModel(CreateItem(), CreateRoot("picker-initial"));
			ManagedToolInstallDialogViewModel reportViewModel = new ManagedToolInstallDialogViewModel(CreateItem(), CreateRoot("report-initial"));
			await Task.WhenAll(pickerViewModel.InitializationTask, reportViewModel.InitializationTask);
			TaskCompletionSource reportPublished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool? pickerFailurePublishedOnUiThread = null;
			bool? reportPublishedOnUiThread = null;
			pickerViewModel.PropertyChanged += (_, args) =>
			{
				if (args.PropertyName == nameof(pickerViewModel.ValidationError)
					&& pickerViewModel.ValidationError == "Unable to choose the managed tools folder.")
				{
					pickerFailurePublishedOnUiThread = Dispatcher.UIThread.CheckAccess();
				}
			};
			reportViewModel.PropertyChanged += (_, args) =>
			{
				if (args.PropertyName == nameof(reportViewModel.ValidationError)
					&& reportViewModel.ValidationError == "Unable to validate the managed tools folder.")
				{
					reportPublishedOnUiThread = Dispatcher.UIThread.CheckAccess();
					reportPublished.TrySetResult();
				}
			};

			Window owner = new Window();
			try
			{
				await Task.Run(() => pickerViewModel.BrowseAsync(owner, (_, _) => throw new IOException("picker failed")));
				await Task.Run(reportViewModel.ReportValidationError);
				await reportPublished.Task.WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				owner.Close();
			}

			Assert.True(pickerFailurePublishedOnUiThread);
			Assert.True(reportPublishedOnUiThread);
		}

		[AvaloniaFact]
		public async Task ReportValidationErrorPreservesSpecificAndInFlightValidationResults()
		{
			string initialRoot = CreateRoot("report-initial");
			string pendingRoot = CreateRoot("report-pending");
			string invalidRoot = CreateRoot("report-invalid");
			const string SpecificError = "The selected folder is not writable.";
			TaskCompletionSource pendingValidationEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releasePendingValidation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			(bool IsValid, string NormalizedRoot, string? Error) ValidateRoot(string selectedRoot, ToolId _)
			{
				if (String.Equals(selectedRoot, pendingRoot, StringComparison.Ordinal))
				{
					pendingValidationEntered.TrySetResult();
					releasePendingValidation.Task.GetAwaiter().GetResult();
				}
				return String.Equals(selectedRoot, invalidRoot, StringComparison.Ordinal)
					? (false, selectedRoot, SpecificError)
					: (true, selectedRoot, null);
			}

			ManagedToolInstallDialogViewModel viewModel = new ManagedToolInstallDialogViewModel(CreateItem(), initialRoot, validateRoot: ValidateRoot);
			await viewModel.InitializationTask;
			Task pendingBrowse = BrowseAsync(viewModel, (_, _) => Task.FromResult<string?>(pendingRoot));
			try
			{
				await pendingValidationEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				viewModel.ReportValidationError();
			}
			finally
			{
				releasePendingValidation.TrySetResult();
			}
			await pendingBrowse;

			Assert.Equal(pendingRoot, viewModel.ManagedToolsRoot);
			Assert.True(viewModel.CanInstall);
			Assert.Null(viewModel.ValidationError);

			await BrowseAsync(viewModel, (_, _) => Task.FromResult<string?>(invalidRoot));
			Assert.Equal(SpecificError, viewModel.ValidationError);
			viewModel.ReportValidationError();
			Assert.Equal(SpecificError, viewModel.ValidationError);
		}

		[AvaloniaFact]
		public async Task FaultedInitializationDoesNotBlockLaterSelections()
		{
			string initialRoot = CreateRoot("faulted-initialization");
			string globalRoot = CreateRoot("global-after-fault");
			string selectedRoot = CreateRoot("selected-after-fault");
			TaskCompletionSource validationEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseValidation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ManagedToolInstallDialogViewModel viewModel = new ManagedToolInstallDialogViewModel(
				CreateItem(),
				initialRoot,
				globalRoot,
				validateRoot: (root, _) =>
				{
					if (String.Equals(root, initialRoot, StringComparison.Ordinal))
					{
						validationEntered.TrySetResult();
						releaseValidation.Task.GetAwaiter().GetResult();
					}
					return (true, root, null);
				});
			bool throwOnInitializationPublication = true;
			viewModel.PropertyChanged += (_, args) =>
			{
				if (throwOnInitializationPublication
					&& args.PropertyName == nameof(viewModel.CanInstall)
					&& viewModel.CanInstall)
				{
					throwOnInitializationPublication = false;
					throw new InvalidOperationException("Initialization publication failed.");
				}
			};

			try
			{
				await validationEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				releaseValidation.TrySetResult();
			}
			await Assert.ThrowsAsync<InvalidOperationException>(() => viewModel.InitializationTask);

			Assert.True(viewModel.IsInitialized);
			await viewModel.UseGlobalFolderAsync();
			Assert.Equal(globalRoot, viewModel.ManagedToolsRoot);
			await BrowseAsync(viewModel, (_, _) => Task.FromResult<string?>(selectedRoot));

			Assert.Equal(selectedRoot, viewModel.ManagedToolsRoot);
			Assert.True(viewModel.CanInstall);
			Assert.False(viewModel.HasValidationError);
		}

		[AvaloniaFact]
		public async Task DialogIsShownWhileInitialValidationIsPending()
		{
			TaskCompletionSource validationEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseValidation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Window owner = new Window();
			try
			{
				owner.Show();
				Task<ManagedToolInstallRequest?> showTask = ManagedToolInstallDialog.ShowAsync(
					owner,
					CreateItem(),
					CreateRoot("initial"),
					validateRoot: (selectedRoot, _) =>
					{
						validationEntered.TrySetResult();
						releaseValidation.Task.GetAwaiter().GetResult();
						return (true, selectedRoot, null);
					});
				await validationEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));

				ManagedToolInstallDialog dialog = Assert.IsType<ManagedToolInstallDialog>(Assert.Single(owner.OwnedWindows));
				Assert.True(dialog.IsVisible);
				ManagedToolInstallDialogViewModel viewModel = Assert.IsType<ManagedToolInstallDialogViewModel>(dialog.DataContext);
				Assert.False(viewModel.CanInstall);
				Button browseButton = dialog.GetVisualDescendants().OfType<Button>().Single(button => Equals(button.Content, "Browse..."));
				Assert.False(browseButton.IsEnabled);

				releaseValidation.TrySetResult();
				await viewModel.InitializationTask;
				Assert.True(browseButton.IsEnabled);
				dialog.Close((ManagedToolInstallRequest?)null);
				Assert.Null(await showTask);
			}
			finally
			{
				releaseValidation.TrySetResult();
				for (int index = owner.OwnedWindows.Count - 1; index >= 0; index--)
				{
					owner.OwnedWindows[index].Close();
				}
				owner.Close();
			}
		}

		[AvaloniaFact]
		public async Task MissingOwnerReturnsNull()
		{
			ManagedToolInstallRequest? request = await ManagedToolInstallDialog.ShowAsync(
				null,
				CreateItem(),
				CreateRoot("initial"));

			Assert.Null(request);
		}

		string CreateRoot(string name)
		{
			string root = Path.Combine(_tempRoot, name);
			Directory.CreateDirectory(root);
			return root;
		}

		static async Task BrowseAsync(ManagedToolInstallDialogViewModel viewModel, ManagedToolFolderPicker pickFolder)
		{
			Window owner = new Window();
			try
			{
				await viewModel.BrowseAsync(owner, pickFolder);
			}
			finally
			{
				owner.Close();
			}
		}

		static IToolCatalogItem CreateItem() => new DialogToolCatalogItem();

		sealed class DialogToolCatalogItem : IToolCatalogItem
		{
			public ToolId Id { get; } = new ToolId("managed-dialog-tool");
			public string Name { get; } = "Managed dialog tool";
			public string Description { get; } = String.Empty;
			public ToolDeploymentInfo? Latest => null;
			public bool IsInstallReady => true;
			public CurrentToolDeploymentInfo? Current => null;
			public PendingToolDeploymentInfo? Pending => null;
			public ToolSourceInfo? Source => null;
			public IReadOnlyList<string> DependencyNames { get; } = Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; } = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions { get; } = Array.Empty<ToolExtensionInfo>();
			public bool IsPinned => false;
			public int PinOrder => 0;

#pragma warning disable CS0067
			public event Action? OnItemChanged;
#pragma warning restore CS0067

			public void Cancel() { }
			public void Install() { }
			public void Uninstall() { }
			public void Run() { }
			public void OpenDirectory() { }
		}
	}
}
