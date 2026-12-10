// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	internal delegate Task TerminalLaunchDialogDelegate(IToolProfileCatalogItem item);

	/// <summary>Transient profile choice with remembered per-profile terminal directories.</summary>
	internal class TerminalLaunchViewModel : ObservableObject, IDisposable
	{
		readonly IToolProfileCatalogItem _item;
		readonly IToolLaunchSettingsService _launchSettings;
		readonly Dictionary<ToolLaunchProfileId, string> _chosenDirectories = new Dictionary<ToolLaunchProfileId, string>();
		readonly Func<string, bool> _directoryExists;
		readonly ILogger? _logger;
		ToolLaunchProfile? _selectedProfile;
		string _workingDirectory = String.Empty;
		string? _error;
		string? _selectedCommandKey;
		ToolLaunchContext? _launchContext;
		string? _resolvedTarget;
		CancellationTokenSource? _validationCancellation;
		int _validationGeneration;
		bool _canLaunch;
		bool _isValidating;
		bool _isLaunching;
		bool _disposed;
		bool _hasLaunched;

		public IReadOnlyList<ToolLaunchProfile> Profiles { get; }
		public string Title => $"Run in terminal - {_item.Name}";
		public bool IsDirectoryFixed => !String.IsNullOrEmpty(SelectedProfile?.Command.WorkingDirectory);
		public bool CanChooseDirectory => !IsLaunching && SelectedProfile != null && !IsDirectoryFixed;
		public bool CanCancel => !IsLaunching || IsValidating;
		public string DirectoryExplanation => IsDirectoryFixed
			? "This launch profile fixes the working directory. Choose another profile to use a different directory."
			: "The last directory used for this tool and launch profile is remembered. Nothing is inferred from command arguments.";
		public bool CanLaunch
		{
			get => _canLaunch && !IsLaunching;
			private set => SetProperty(ref _canLaunch, value);
		}
		public bool IsValidating
		{
			get => _isValidating;
			private set
			{
				if (SetProperty(ref _isValidating, value))
				{
					OnPropertyChanged(nameof(CanCancel));
				}
			}
		}
		public bool IsLaunching
		{
			get => _isLaunching;
			private set
			{
				if (SetProperty(ref _isLaunching, value))
				{
					OnPropertyChanged(nameof(CanCancel));
					OnPropertyChanged(nameof(CanChooseDirectory));
					OnPropertyChanged(nameof(CanLaunch));
				}
			}
		}
		public bool HasError => Error != null;
		internal Task ValidationTask { get; private set; } = Task.CompletedTask;

		public ToolLaunchProfile? SelectedProfile
		{
			get => _selectedProfile;
			set
			{
				if (!IsLaunching && SetProperty(ref _selectedProfile, value))
				{
					UpdateDirectory();
					OnPropertyChanged(nameof(IsDirectoryFixed));
					OnPropertyChanged(nameof(CanChooseDirectory));
					OnPropertyChanged(nameof(DirectoryExplanation));
				}
			}
		}

		public string WorkingDirectory
		{
			get => _workingDirectory;
			set
			{
				if (!IsLaunching && !IsDirectoryFixed && _workingDirectory != value)
				{
					CanLaunch = false;
					SetProperty(ref _workingDirectory, value);
					if (SelectedProfile != null)
					{
						_chosenDirectories[SelectedProfile.Id] = value;
					}
					StartValidation();
				}
			}
		}

		public string? Error
		{
			get => _error;
			private set
			{
				SetProperty(ref _error, value);
				OnPropertyChanged(nameof(HasError));
				OnPropertyChanged(nameof(CanLaunch));
			}
		}

		public TerminalLaunchViewModel(IToolProfileCatalogItem item, Func<string, bool>? directoryExists = null, ILogger? logger = null, IToolLaunchSettingsService? launchSettings = null)
		{
			_item = item;
			_launchSettings = launchSettings ?? NullToolLaunchSettingsService.Instance;
			_directoryExists = directoryExists ?? Directory.Exists;
			_logger = logger;
			Profiles = item.GetProfiles().Where(profile => SupportsTerminal(profile.Command)).ToArray();
			_selectedProfile = Profiles.FirstOrDefault(profile => profile.Id == item.SelectedProfile?.Id);
			UpdateDirectory();
		}

		internal static bool SupportsTerminal(ToolCommand command)
			=> command.Children == null && !String.IsNullOrEmpty(command.FileName)
				&& (command.LaunchHelper == null || command.LaunchHelper == "terminal")
				&& (TerminalLaunchCommand.IsNativeExecutable(command.FileName) || !Path.HasExtension(command.FileName));

		void UpdateDirectory()
		{
			CanLaunch = false;
			// This is a transient launch snapshot, not the persisted workspace selection.
			_selectedCommandKey = SelectedProfile == null ? null : ToolLaunchProfileSelection.GetCommandKey(SelectedProfile.Command);
			try
			{
				_launchContext = _item.GetLaunchContext();
				if (SelectedProfile == null)
				{
					_workingDirectory = String.Empty;
				}
				else if (IsDirectoryFixed)
				{
					ToolCommand command = _launchContext?.ExternalExecutablePath == null ? SelectedProfile.Command : ToolCatalog.ExpandExternalCommand(SelectedProfile.Command);
					_workingDirectory = ToolCommand.ResolveWorkingDirectory(_launchContext?.ApplicationDirectory.FullName ?? String.Empty, command.WorkingDirectory);
				}
				else if (_chosenDirectories.TryGetValue(SelectedProfile.Id, out string? chosenDirectory))
				{
					_workingDirectory = chosenDirectory;
				}
				else
				{
					_workingDirectory = _launchSettings.GetTerminalWorkingDirectory(_item.Id, SelectedProfile, Profiles)
						?? Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
				}
				StartValidation();
			}
			catch (ArgumentException)
			{
				CancelValidation();
				ValidationTask = Task.CompletedTask;
				_workingDirectory = SelectedProfile?.Command.WorkingDirectory ?? String.Empty;
				Error = "The profile has an invalid working directory.";
			}
			catch (Exception exception) when (exception is not OperationCanceledException)
			{
				CancelValidation();
				ValidationTask = Task.CompletedTask;
				_workingDirectory = String.Empty;
				_logger?.LogWarning(exception, "Unable to read the terminal working directory for tool {ToolId}", _item.Id);
				Error = "The saved working directory could not be read. Choose a folder for this launch.";
			}
			OnPropertyChanged(nameof(WorkingDirectory));
		}

		bool ValidateLaunchState(ToolLaunchContext? validatedContext = null)
		{
			if (_disposed || _hasLaunched)
			{
				return false;
			}
			if (!OperatingSystem.IsWindows())
			{
				Error = "Run in terminal is currently available only on Windows.";
				return false;
			}
			ToolLaunchContext? context = _item.GetLaunchContext();
			if (context == null || (_item.ToolOwned == null && !String.IsNullOrWhiteSpace(_item.LifecycleError))
				|| _item.ToolOwned is { CanLaunch: false } || _item.Pending is { Failed: false })
			{
				Error = "The tool is unavailable or an install/uninstall is in progress.";
				return false;
			}
			if (Profiles.Count == 0)
			{
				Error = "No compatible native launch profile is available. Run in terminal on Windows supports .exe and .com commands, not scripts or batch launchers.";
				return false;
			}
			if (SelectedProfile == null || !Profiles.Contains(SelectedProfile))
			{
				Error = "Choose a current native launch profile. A missing saved selection is not replaced automatically.";
				return false;
			}
			ToolLaunchProfile? current = ResolveSelectedProfile();
			if (current == null || ToolLaunchProfileSelection.GetCommandKey(current.Command) != _selectedCommandKey
				|| _launchContext == null || validatedContext != null && !context.MatchesApplication(validatedContext, compareRuntimePaths: false))
			{
				Error = "The launch profile changed while this dialog was open. Close it and choose the current profile.";
				return false;
			}
			return true;
		}

		ToolLaunchProfile? ResolveSelectedProfile()
		{
			if (SelectedProfile == null)
			{
				return null;
			}
			IReadOnlyList<ToolLaunchProfile> profiles = _item.GetProfiles();
			return SelectedProfile.Id.ExternalIdentity == null
				? profiles.FirstOrDefault(profile => profile.Id == SelectedProfile.Id)
				: ToolLaunchProfileSelection.FromProfile(SelectedProfile).Resolve(profiles);
		}

		void StartValidation()
		{
			CancelValidation();
			ValidationTask = Task.CompletedTask;
			if (!ValidateLaunchState() || SelectedProfile == null || _launchContext == null)
			{
				return;
			}
			string directory = WorkingDirectory;
			if (String.IsNullOrEmpty(directory) || directory.Contains('\0', StringComparison.Ordinal) || !Path.IsPathFullyQualified(directory))
			{
				Error = "The working directory must be an existing, fully qualified folder.";
				return;
			}
			Error = null;
			IsValidating = true;
			_validationCancellation = new CancellationTokenSource();
			ToolCommand command = _launchContext.ExternalExecutablePath == null ? SelectedProfile.Command : ToolCatalog.ExpandExternalCommand(SelectedProfile.Command);
			ToolLaunchContext? context = _item.GetLaunchContext();
			if (context != null)
			{
				ValidationTask = ValidateDirectoryAsync(directory, _launchContext, context, command.FileName, _validationGeneration, _validationCancellation.Token);
			}
		}

		async Task ValidateDirectoryAsync(string directory, ToolLaunchContext expected, ToolLaunchContext context, string fileName, int generation, CancellationToken cancellationToken)
		{
			bool exists;
			bool matches = false;
			string? resolvedTarget = null;
			try
			{
				// Coalesce typing before starting a potentially slow network filesystem probe.
				await Task.Delay(150, cancellationToken).ConfigureAwait(false);
				matches = await Task.Run(() => context.MatchesApplication(expected), cancellationToken).ConfigureAwait(false);
				exists = matches && await Task.Run(() => _directoryExists(directory), cancellationToken).ConfigureAwait(false);
				if (exists)
				{
					resolvedTarget = await Task.Run(() => ToolCommand.ResolveExecutablePath(context.ApplicationDirectory.FullName, directory, fileName), cancellationToken).ConfigureAwait(false);
				}
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				return;
			}
			catch (Exception exception)
			{
				_logger?.LogWarning(exception, "Unable to validate the terminal working directory");
				exists = false;
			}
			if (cancellationToken.IsCancellationRequested)
			{
				return;
			}
			await Dispatcher.UIThread.InvokeAsync(() =>
			{
				if (_disposed || generation != _validationGeneration)
				{
					return;
				}
				IsValidating = false;
				if (!ValidateLaunchState(context))
				{
					return;
				}
				Error = !matches ? "The launch profile changed while this dialog was open. Close it and choose the current profile."
					: exists ? null : "The working directory must be an existing, fully qualified folder.";
				_resolvedTarget = resolvedTarget;
				CanLaunch = exists;
			});
		}

		void CancelValidation()
		{
			_validationGeneration++;
			_validationCancellation?.Cancel();
			_validationCancellation?.Dispose();
			_validationCancellation = null;
			CanLaunch = false;
			IsValidating = false;
		}

		public async Task<bool> TryLaunchAsync()
		{
			if (IsLaunching || !ValidateLaunchState() || SelectedProfile == null)
			{
				CanLaunch = false;
				return false;
			}
			if (!CanLaunch)
			{
				return false;
			}
			ToolLaunchProfile? current = ResolveSelectedProfile();
			ToolLaunchContext? context = _item.GetLaunchContext();
			if (current == null || context == null)
			{
				return false;
			}
			ToolLaunchContext expected = _launchContext!;
			string directory = WorkingDirectory;
			string? resolvedTarget = _resolvedTarget;
			bool directoryFixed = IsDirectoryFixed;
			int generation = _validationGeneration;
			CancellationToken cancellationToken = _validationCancellation?.Token ?? CancellationToken.None;
			CanLaunch = false;
			IsValidating = true;
			IsLaunching = true;
			try
			{
				try
				{
					bool unchanged = await Task.Run(() =>
					{
						ToolCommand command = context.ExternalExecutablePath == null ? current.Command : ToolCatalog.ExpandExternalCommand(current.Command);
						string target = ToolCommand.ResolveExecutablePath(context.ApplicationDirectory.FullName, directory, command.FileName);
						return context.MatchesApplication(expected) && String.Equals(target, resolvedTarget, StringComparison.OrdinalIgnoreCase)
							&& (!directoryFixed || String.Equals(ToolCommand.ResolveWorkingDirectory(context.ApplicationDirectory.FullName, command.WorkingDirectory), directory, StringComparison.OrdinalIgnoreCase));
					}, cancellationToken);
					if (_disposed || generation != _validationGeneration)
					{
						return false;
					}
					IsValidating = false;
					if (!ValidateLaunchState(context))
					{
						return false;
					}
					if (!unchanged)
					{
						CanLaunch = false;
						Error = "The launch target changed while this dialog was open. Close it and choose the current profile.";
						return false;
					}
				}
				catch (OperationCanceledException) when (_disposed || generation != _validationGeneration)
				{
					return false;
				}
				catch (Exception exception) when (exception is not OperationCanceledException)
				{
					IsValidating = false;
					CanLaunch = false;
					_logger?.LogWarning(exception, "Unable to revalidate the terminal target for tool {ToolId}", _item.Id);
					Error = "The launch target could not be checked. Close this dialog and try again.";
					return false;
				}
				TerminalLaunchResult result = await Task.Run(() =>
				{
					ToolLaunchContext? latest = _item.GetLaunchContext();
					return latest != null && latest.MatchesApplication(expected)
						? _item.RunProfileInTerminal(current.Id, directory)
						: new TerminalLaunchResult(false, "The launch target changed while this dialog was open. Close it and choose the current profile.");
				}, cancellationToken);
				Error = result.Accepted ? null : result.Error ?? "The terminal handoff was not accepted.";
				CanLaunch = !result.Accepted;
				if (result.Accepted)
				{
					_hasLaunched = true;
					CancelValidation();
					if (!directoryFixed)
					{
						try
						{
							_launchSettings.SetTerminalWorkingDirectory(_item.Id, current, _item.GetProfiles(), directory);
						}
						catch (OperationCanceledException exception)
						{
							_logger?.LogInformation(exception, "Saving the terminal working directory was canceled for tool {ToolId}", _item.Id);
							Error = "The terminal was opened, but saving its working directory was canceled.";
						}
						catch (Exception exception)
						{
							_logger?.LogWarning(exception, "Terminal opened but its working directory could not be saved for tool {ToolId}", _item.Id);
							Error = "The terminal was opened, but its working directory could not be saved.";
						}
					}
				}
				return result.Accepted;
			}
			finally
			{
				IsLaunching = false;
			}
		}

		public void ReportError(string message) => Error = message;

		public void Dispose()
		{
			if (!_disposed)
			{
				_disposed = true;
				CancelValidation();
			}
		}
	}
}
