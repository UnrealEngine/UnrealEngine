// Copyright Epic Games, Inc. All Rights Reserved.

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
		string? _deploymentDirectory;
		CancellationTokenSource? _validationCancellation;
		int _validationGeneration;
		bool _canLaunch;
		bool _isValidating;
		bool _disposed;
		bool _hasLaunched;

		public IReadOnlyList<ToolLaunchProfile> Profiles { get; }
		public string Title => $"Run in terminal - {_item.Name}";
		public bool IsDirectoryFixed => !String.IsNullOrEmpty(SelectedProfile?.Command.WorkingDirectory);
		public bool CanChooseDirectory => SelectedProfile != null && !IsDirectoryFixed;
		public string DirectoryExplanation => IsDirectoryFixed
			? "This launch profile fixes the working directory. Choose another profile to use a different directory."
			: "The last directory used for this tool and launch profile is remembered. Nothing is inferred from command arguments.";
		public bool CanLaunch
		{
			get => _canLaunch;
			private set => SetProperty(ref _canLaunch, value);
		}
		public bool IsValidating
		{
			get => _isValidating;
			private set => SetProperty(ref _isValidating, value);
		}
		public bool HasError => Error != null;
		internal Task ValidationTask { get; private set; } = Task.CompletedTask;

		public ToolLaunchProfile? SelectedProfile
		{
			get => _selectedProfile;
			set
			{
				if (SetProperty(ref _selectedProfile, value))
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
				if (!IsDirectoryFixed && _workingDirectory != value)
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
			_deploymentDirectory = _item.Current?.Dir?.FullName;
			try
			{
				if (SelectedProfile == null)
				{
					_workingDirectory = String.Empty;
				}
				else if (IsDirectoryFixed)
				{
					_workingDirectory = ToolCommand.ResolveWorkingDirectory(_item.Current?.Dir?.FullName ?? String.Empty, SelectedProfile.Command.WorkingDirectory);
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

		bool ValidateLaunchState()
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
			if (_item.Current?.Dir == null || !String.IsNullOrWhiteSpace(_item.LifecycleError) || (_item.Pending != null && !_item.Pending.Failed))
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
			ToolLaunchProfile? current = _item.GetProfiles().FirstOrDefault(profile => profile.Id == SelectedProfile.Id);
			if (current == null || ToolLaunchProfileSelection.GetCommandKey(current.Command) != _selectedCommandKey
				|| !String.Equals(_item.Current.Dir.FullName, _deploymentDirectory, StringComparison.OrdinalIgnoreCase))
			{
				Error = "The launch profile changed while this dialog was open. Close it and choose the current profile.";
				return false;
			}
			return true;
		}

		void StartValidation()
		{
			CancelValidation();
			ValidationTask = Task.CompletedTask;
			if (!ValidateLaunchState())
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
			ValidationTask = ValidateDirectoryAsync(directory, _validationGeneration, _validationCancellation.Token);
		}

		async Task ValidateDirectoryAsync(string directory, int generation, CancellationToken cancellationToken)
		{
			bool exists;
			try
			{
				// Coalesce typing before starting a potentially slow network filesystem probe.
				await Task.Delay(150, cancellationToken).ConfigureAwait(false);
				exists = await Task.Run(() => _directoryExists(directory), cancellationToken).ConfigureAwait(false);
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
				if (!ValidateLaunchState())
				{
					return;
				}
				Error = exists ? null : "The working directory must be an existing, fully qualified folder.";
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

		public bool TryLaunch()
		{
			if (!ValidateLaunchState() || SelectedProfile == null)
			{
				CanLaunch = false;
				return false;
			}
			if (!CanLaunch)
			{
				return false;
			}
			// The catalog retains authoritative launch-time checks. Do not repeat preview I/O here.
			TerminalLaunchResult result = _item.RunProfileInTerminal(SelectedProfile.Id, WorkingDirectory);
			Error = result.Accepted ? null : result.Error ?? "The terminal handoff was not accepted.";
			if (result.Accepted)
			{
				_hasLaunched = true;
				CancelValidation();
				if (!IsDirectoryFixed)
				{
					try
					{
						_launchSettings.SetTerminalWorkingDirectory(_item.Id, SelectedProfile, Profiles, WorkingDirectory);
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
