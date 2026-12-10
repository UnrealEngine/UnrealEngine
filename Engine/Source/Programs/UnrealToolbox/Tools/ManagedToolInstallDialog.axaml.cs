// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	internal delegate Task<string?> ManagedToolFolderPicker(Window owner, string initialRoot);

	partial class ManagedToolInstallDialog : Window
	{
		readonly ManagedToolInstallDialogViewModel _viewModel;
		readonly ManagedToolFolderPicker _pickFolder;
		readonly ILogger? _logger;

		ManagedToolInstallDialog(IToolCatalogItem item, string initialRoot, string? globalRoot, ManagedToolFolderPicker? pickFolder, ILogger? logger, Func<string, ToolId, (bool IsValid, string NormalizedRoot, string? Error)>? validateRoot)
		{
			InitializeComponent();
			_viewModel = new ManagedToolInstallDialogViewModel(item, initialRoot, globalRoot, validateRoot, logger);
			_pickFolder = pickFolder ?? PickFolderAsync;
			_logger = logger;
			DataContext = _viewModel;
		}

		internal static async Task<ManagedToolInstallRequest?> ShowAsync(
			Window? owner,
			IToolCatalogItem item,
			string initialRoot,
			ManagedToolFolderPicker? pickFolder = null,
			string? globalRoot = null,
			ILogger? logger = null,
			Func<string, ToolId, (bool IsValid, string NormalizedRoot, string? Error)>? validateRoot = null)
		{
			if (owner == null)
			{
				return null;
			}

			ManagedToolInstallDialog dialog = new ManagedToolInstallDialog(item, initialRoot, globalRoot, pickFolder, logger, validateRoot);
			return await dialog.ShowDialog<ManagedToolInstallRequest?>(owner);
		}

		async void OnBrowseClickAsync(object? sender, RoutedEventArgs e)
		{
			try
			{
				await _viewModel.BrowseAsync(this, _pickFolder);
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Unable to browse for a managed tools folder for {ToolId}", _viewModel.ToolId);
				_viewModel.ReportValidationError();
			}
		}

		async void OnUseGlobalFolderClickAsync(object? sender, RoutedEventArgs e)
		{
			try
			{
				await _viewModel.UseGlobalFolderAsync();
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Unable to select the global managed tools folder for {ToolId}", _viewModel.ToolId);
				_viewModel.ReportValidationError();
			}
		}

		void OnInstallClick(object? sender, RoutedEventArgs e)
		{
			ManagedToolInstallRequest? request = _viewModel.CreateInstallRequest();
			if (request != null)
			{
				Close(request);
			}
			else
			{
				_viewModel.ReportValidationError();
			}
		}

		void OnCancelClick(object? sender, RoutedEventArgs e)
		{
			Close((ManagedToolInstallRequest?)null);
		}

		static async Task<string?> PickFolderAsync(Window owner, string initialRoot)
		{
			IStorageProvider storageProvider = owner.StorageProvider;
			FolderPickerOpenOptions options = new FolderPickerOpenOptions
			{
				AllowMultiple = false,
				SuggestedStartLocation = await storageProvider.TryGetFolderFromPathAsync(initialRoot),
			};
			IReadOnlyList<IStorageFolder> folders = await storageProvider.OpenFolderPickerAsync(options);
			if (folders.Count == 0)
			{
				return null;
			}
			return folders[0].TryGetLocalPath() ?? throw new InvalidOperationException("The selected folder does not have a local path.");
		}
	}

	partial class ManagedToolInstallDialogViewModel : ObservableObject
	{
		readonly ToolId _toolId;
		readonly string? _globalToolsRoot;
		readonly Task _initializationTask;
		readonly Func<string, ToolId, (bool IsValid, string NormalizedRoot, string? Error)> _validateRoot;
		readonly ILogger? _logger;
		int _validationGeneration;
		string _managedToolsRoot = String.Empty;
		string? _validatedManagedToolsRoot;

		public string Title { get; }
		internal ToolId ToolId => _toolId;
		public string ManagedToolsRoot
		{
			get => _managedToolsRoot;
			private set => SetProperty(ref _managedToolsRoot, value);
		}

		[ObservableProperty]
		string? _validationError;

		[ObservableProperty]
		bool _isInitialized;

		public string FinalToolDirectory => _validatedManagedToolsRoot != null
			? ManagedToolStorage.GetToolDirectory(_validatedManagedToolsRoot, _toolId).FullName
			: String.Empty;

		public bool HasValidationError => !String.IsNullOrEmpty(ValidationError);
		public bool CanInstall => _validatedManagedToolsRoot != null;
		public bool ShowUseGlobalFolder => _globalToolsRoot != null && !ManagedToolStorage.IsSamePath(ManagedToolsRoot, _globalToolsRoot);
		internal Task InitializationTask => _initializationTask;

		public ManagedToolInstallDialogViewModel(
			IToolCatalogItem item,
			string initialRoot,
			string? globalRoot = null,
			Func<string, ToolId, (bool IsValid, string NormalizedRoot, string? Error)>? validateRoot = null,
			ILogger? logger = null)
		{
			_toolId = item.Id;
			Title = $"Install {item.Name}";
			_validateRoot = validateRoot ?? ValidateRoot;
			_logger = logger;
			_globalToolsRoot = ManagedToolStorage.TryNormalizeRoot(globalRoot, out string normalizedGlobalRoot, out string? _)
				? normalizedGlobalRoot
				: null;
			_initializationTask = InitializeAsync(initialRoot);
		}

		async Task InitializeAsync(string initialRoot)
		{
			try
			{
				await ApplySelectedRootAsync(initialRoot);
			}
			finally
			{
				await Dispatcher.UIThread.InvokeAsync(() => IsInitialized = true);
			}
		}

		public async Task UseGlobalFolderAsync()
		{
			await _initializationTask.ConfigureAwait(ConfigureAwaitOptions.ContinueOnCapturedContext | ConfigureAwaitOptions.SuppressThrowing);
			if (_globalToolsRoot != null)
			{
				await ApplySelectedRootAsync(_globalToolsRoot);
			}
		}

		public async Task BrowseAsync(Window owner, ManagedToolFolderPicker pickFolder)
		{
			await _initializationTask.ConfigureAwait(ConfigureAwaitOptions.ContinueOnCapturedContext | ConfigureAwaitOptions.SuppressThrowing);
			string? selectedRoot;
			try
			{
				selectedRoot = await pickFolder(owner, ManagedToolsRoot);
			}
			catch (OperationCanceledException)
			{
				return;
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Unable to choose a managed tools folder for {ToolId}", _toolId);
				await Dispatcher.UIThread.InvokeAsync(() => ValidationError = "Unable to choose the managed tools folder.");
				return;
			}

			if (selectedRoot != null)
			{
				await ApplySelectedRootAsync(selectedRoot);
			}
		}

		public ManagedToolInstallRequest? CreateInstallRequest()
			=> _validatedManagedToolsRoot != null ? new ManagedToolInstallRequest(_validatedManagedToolsRoot) : null;

		async Task ApplySelectedRootAsync(string selectedRoot)
		{
			int validationGeneration = Interlocked.Increment(ref _validationGeneration);
			await Dispatcher.UIThread.InvokeAsync(() =>
			{
				if (validationGeneration != Volatile.Read(ref _validationGeneration))
				{
					return;
				}
				_validatedManagedToolsRoot = null;
				ManagedToolsRoot = selectedRoot;
				ValidationError = null;
				OnPropertyChanged(nameof(FinalToolDirectory));
				OnPropertyChanged(nameof(CanInstall));
				OnPropertyChanged(nameof(ShowUseGlobalFolder));
			});
			(bool IsValid, string NormalizedRoot, string? Error) result;
			try
			{
				result = await Task.Run(() => _validateRoot(selectedRoot, _toolId));
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Unable to validate a managed tools folder for {ToolId}", _toolId);
				result = (false, selectedRoot, "Unable to validate the managed tools folder.");
			}
			await Dispatcher.UIThread.InvokeAsync(() =>
			{
				if (validationGeneration != Volatile.Read(ref _validationGeneration))
				{
					return;
				}
				if (result.IsValid)
				{
					_validatedManagedToolsRoot = result.NormalizedRoot;
					ManagedToolsRoot = result.NormalizedRoot;
				}
				ValidationError = result.Error;
				OnPropertyChanged(nameof(FinalToolDirectory));
				OnPropertyChanged(nameof(CanInstall));
				OnPropertyChanged(nameof(ShowUseGlobalFolder));
			});
		}

		internal void ReportValidationError()
		{
			if (!Dispatcher.UIThread.CheckAccess())
			{
				Dispatcher.UIThread.Post(ReportValidationError);
				return;
			}
			ValidationError ??= "Unable to validate the managed tools folder.";
		}

		partial void OnValidationErrorChanged(string? value)
		{
			OnPropertyChanged(nameof(HasValidationError));
		}

		static (bool IsValid, string NormalizedRoot, string? Error) ValidateRoot(string selectedRoot, ToolId toolId)
		{
			bool isValid = ManagedToolStorage.TryValidateSelectedRoot(selectedRoot, toolId, out string normalizedRoot, out string? error);
			return (isValid, normalizedRoot, error);
		}
	}
}
