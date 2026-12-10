// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using Avalonia.Controls;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;
using EpicGames.Horde;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class GeneralSettingsViewModel : ObservableObject, IDisposable
	{
		const string AuthenticatedStatus = "Authenticated";
		const string SignInRequiredStatus = "Sign-in required";

		record class ConnectionState(string ServerUrl, string ServerStatus, bool IsAuthenticationResult = false)
		{
			public static ConnectionState NoServerConfigured { get; } = new ConnectionState("No client configured", "Status unavailable");
		}

		readonly SettingsContext _context;
		readonly IHordeClientProvider _hordeClientProvider;
		readonly IToolCatalog? _toolCatalog;
		readonly ILogger<GeneralSettingsViewModel>? _logger;
		readonly CancellationTokenSource _disposeCancellationSource = new CancellationTokenSource();
		readonly JsonConfig<GeneralSettings>? _generalConfig;
		readonly ManagedToolRootProbe _managedToolRootProbe;
		readonly Func<string, (bool IsValid, string NormalizedRoot, string? Error)> _validateManagedToolsRoot;
		readonly Task _managedToolsRootInitializationTask = Task.CompletedTask;
		readonly DispatcherTimer _accessTokenStateTimer;
		int _managedToolsRootValidationGeneration;

		[ObservableProperty]
		int _selectedThemeIndex;

		[ObservableProperty]
		bool _autoUpdate;

		[ObservableProperty]
		string _serverUrl = String.Empty;

		[ObservableProperty]
		string _serverStatus = String.Empty;

		[ObservableProperty]
		bool _isConnecting;

		[ObservableProperty]
		bool _isCheckingForToolUpdates;

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(HasToolUpdateStatus))]
		string _toolUpdateStatus = String.Empty;

		[ObservableProperty]
		bool _hasToolUpdateError;

		public bool HasToolUpdateStatus => !String.IsNullOrEmpty(ToolUpdateStatus);
		public PerforceSettingsViewModel? PerforceSettings { get; }
		public bool HasPerforceSettings => PerforceSettings != null;

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(CanResetManagedToolsRoot))]
		string _managedToolsRoot = String.Empty;

		[ObservableProperty]
		bool _alwaysUseGlobalManagedToolsRoot;

		[ObservableProperty]
		string? _managedToolsRootError;

		[ObservableProperty]
		string? _managedToolsPreferenceError;

		public bool HasManagedToolsRootError => !String.IsNullOrEmpty(ManagedToolsRootError);
		public bool HasManagedToolsPreferenceError => !String.IsNullOrEmpty(ManagedToolsPreferenceError);
		public bool CanResetManagedToolsRoot => _generalConfig != null
			&& !ManagedToolStorage.IsSamePath(ManagedToolsRoot, ToolCatalog.GetToolsDir().FullName);
		internal Task ManagedToolsRootInitializationTask => _managedToolsRootInitializationTask;

		bool _disposed;
		bool _requestRefresh;
		BackgroundTask<ConnectionState>? _connectTask;
		ConnectionState? _lastAccessTokenState;

		public GeneralSettingsViewModel()
			: this(SettingsContext.Default)
		{
		}

		public GeneralSettingsViewModel(SettingsContext context)
			: this(context, ManagedToolStorage.ProbeRoot)
		{
		}

		internal GeneralSettingsViewModel(
			SettingsContext context,
			ManagedToolRootProbe managedToolRootProbe,
			Func<string, (bool IsValid, string NormalizedRoot, string? Error)>? validateManagedToolsRoot = null,
			DispatcherTimer? accessTokenStateTimer = null)
		{
			_context = context;
			_managedToolRootProbe = managedToolRootProbe;
			_validateManagedToolsRoot = validateManagedToolsRoot ?? ValidateManagedToolsRoot;

			_hordeClientProvider = context.ServiceProvider.GetRequiredService<IHordeClientProvider>();
			_hordeClientProvider.OnStateChanged += StartRefresh;
			_hordeClientProvider.OnAccessTokenStateChanged += OnAccessTokenStateChanged;

			_toolCatalog = context.ServiceProvider.GetService<IToolCatalog>();
			JsonConfig<PerforceConnectionSettings>? perforceConfig = context.ServiceProvider.GetService<JsonConfig<PerforceConnectionSettings>>();
			if (perforceConfig != null && _toolCatalog is IWorkspaceProfileLoading profiles)
			{
				PerforceSettings = new PerforceSettingsViewModel(perforceConfig, profiles, context.ServiceProvider.GetRequiredService<ILogger<PerforceSettingsViewModel>>());
			}
			_logger = context.ServiceProvider.GetService<ILogger<GeneralSettingsViewModel>>();
			_autoUpdate = _toolCatalog?.AutoUpdate ?? true;

			_generalConfig = context.ServiceProvider.GetService<JsonConfig<GeneralSettings>>();
			_selectedThemeIndex = (int)(_generalConfig?.Current.Theme ?? AppTheme.Dark);
			_alwaysUseGlobalManagedToolsRoot = _generalConfig?.Current.AlwaysUseGlobalManagedToolsRoot ?? false;
			_managedToolsRootInitializationTask = InitializeManagedToolsRoot();

			ServerUrl = HordeOptions.GetDefaultServerUrl()?.ToString() ?? "Unknown";
			ServerStatus = "Unknown";

			// Token expiry does not always raise an event. Check validity without starting authentication.
			_accessTokenStateTimer = accessTokenStateTimer ?? new DispatcherTimer { Interval = TimeSpan.FromSeconds(5.0) };
			_accessTokenStateTimer.Tick += (_, _) => UpdateAccessTokenState();
			_accessTokenStateTimer.Start();

			StartRefresh();
		}

		public async void Dispose()
		{
			if (_disposed)
			{
				return;
			}
			_disposed = true;
			PerforceSettings?.Dispose();
			_accessTokenStateTimer.Stop();
			_disposeCancellationSource.Cancel();
			_hordeClientProvider.OnStateChanged -= StartRefresh;
			_hordeClientProvider.OnAccessTokenStateChanged -= OnAccessTokenStateChanged;

			if (_connectTask != null)
			{
				await _connectTask.DisposeAsync();
				_connectTask = null;
			}
			_disposeCancellationSource.Dispose();
		}

		partial void OnSelectedThemeIndexChanged(int value)
		{
			AppTheme theme = (AppTheme)value;
			if (_generalConfig != null)
			{
				GeneralSettings settings = _generalConfig.Current;
				settings.Theme = theme;
				_generalConfig.UpdateSettings(settings);
			}
			App.ApplyTheme(theme);
		}

		partial void OnAutoUpdateChanged(bool value)
		{
			if (_toolCatalog != null)
			{
				_toolCatalog.AutoUpdate = value;
			}
		}

		partial void OnAlwaysUseGlobalManagedToolsRootChanged(bool value)
		{
			if (_generalConfig == null)
			{
				return;
			}

			GeneralSettings current = _generalConfig.Current;
			try
			{
				GeneralSettings next = new GeneralSettings
				{
					Theme = current.Theme,
					ManagedToolsRoot = current.ManagedToolsRoot,
					AlwaysUseGlobalManagedToolsRoot = value,
				};
				bool settingsChanged = _generalConfig.UpdateSettings(next);
				if (!settingsChanged && _generalConfig.Current.AlwaysUseGlobalManagedToolsRoot != value)
				{
					throw new InvalidOperationException("The managed tools preference was not persisted.");
				}
				ManagedToolsPreferenceError = null;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is InvalidOperationException)
			{
				_alwaysUseGlobalManagedToolsRoot = current.AlwaysUseGlobalManagedToolsRoot;
				OnPropertyChanged(nameof(AlwaysUseGlobalManagedToolsRoot));
				ManagedToolsPreferenceError = "Unable to save the managed tools preference.";
			}
		}

		partial void OnManagedToolsRootErrorChanged(string? value)
		{
			OnPropertyChanged(nameof(HasManagedToolsRootError));
		}

		partial void OnManagedToolsPreferenceErrorChanged(string? value)
		{
			OnPropertyChanged(nameof(HasManagedToolsPreferenceError));
		}

		internal static string NormalizeManagedToolsRootForDisplay(string root, out string? error)
			=> ManagedToolStorage.TryNormalizeRoot(root, out string normalizedRoot, out error) ? normalizedRoot : root;

		Task InitializeManagedToolsRoot()
		{
			string? persistedRoot = _generalConfig?.Current.ManagedToolsRoot;
			if (String.IsNullOrWhiteSpace(persistedRoot))
			{
				ManagedToolsRoot = NormalizeManagedToolsRootForDisplay(ToolCatalog.GetToolsDir().FullName, out string? error);
				ManagedToolsRootError = error;
				return Task.CompletedTask;
			}

			ManagedToolsRoot = persistedRoot;
			return ValidatePersistedManagedToolsRootAsync(persistedRoot);
		}

		async Task ValidatePersistedManagedToolsRootAsync(string persistedRoot)
		{
			string? initialError = ManagedToolsRootError;
			ManagedToolRootStatus status;
			try
			{
				status = await Task.Run(() => _managedToolRootProbe(persistedRoot));
			}
			catch (Exception)
			{
				await Dispatcher.UIThread.InvokeAsync(() =>
				{
					if ((_generalConfig == null || String.Equals(_generalConfig.Current.ManagedToolsRoot, persistedRoot, StringComparison.Ordinal))
						&& String.Equals(ManagedToolsRootError, initialError, StringComparison.Ordinal))
					{
						ManagedToolsRootError = "Unable to validate the managed tools folder.";
					}
				});
				return;
			}
			await Dispatcher.UIThread.InvokeAsync(() =>
			{
				if ((_generalConfig != null && !String.Equals(_generalConfig.Current.ManagedToolsRoot, persistedRoot, StringComparison.Ordinal))
					|| !String.Equals(ManagedToolsRootError, initialError, StringComparison.Ordinal))
				{
					return;
				}
				if (status.Availability == ManagedToolRootAvailability.Invalid || status.Availability == ManagedToolRootAvailability.Inaccessible)
				{
					ManagedToolsRootError = status.Error;
				}
				else
				{
					ManagedToolsRoot = status.NormalizedRoot!;
					ManagedToolsRootError = null;
				}
			});
		}

		public async Task BrowseManagedToolsRootAsync()
		{
			Window? window = _context.SettingsWindow;
			if (window == null)
			{
				return;
			}

			try
			{
				IStorageProvider storageProvider = window.StorageProvider;
				FolderPickerOpenOptions options = new FolderPickerOpenOptions();
				options.AllowMultiple = false;
				options.SuggestedStartLocation = await storageProvider.TryGetFolderFromPathAsync(ManagedToolsRoot);

				IReadOnlyList<IStorageFolder> folders = await storageProvider.OpenFolderPickerAsync(options);
				if (folders.Count == 0)
				{
					return;
				}

				string? selectedRoot = folders[0].TryGetLocalPath();
				if (selectedRoot == null)
				{
					ManagedToolsRootError = "The selected folder does not have a local path.";
					return;
				}
				await TryApplyManagedToolsRootAsync(selectedRoot);
			}
			catch (OperationCanceledException)
			{
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is InvalidOperationException)
			{
				ManagedToolsRootError = "Unable to choose the managed tools folder.";
			}
		}

		public void ResetManagedToolsRoot()
		{
			if (_generalConfig == null)
			{
				ManagedToolsRootError = "Managed tools settings are unavailable.";
				return;
			}

			string defaultRoot = NormalizeManagedToolsRootForDisplay(ToolCatalog.GetToolsDir().FullName, out string? error);
			if (error != null)
			{
				ManagedToolsRootError = error;
				return;
			}

			Interlocked.Increment(ref _managedToolsRootValidationGeneration);
			GeneralSettings current = _generalConfig.Current;
			GeneralSettings next = new GeneralSettings
			{
				Theme = current.Theme,
				ManagedToolsRoot = null,
				AlwaysUseGlobalManagedToolsRoot = current.AlwaysUseGlobalManagedToolsRoot,
			};

			try
			{
				bool settingsChanged = _generalConfig.UpdateSettings(next);
				if (!settingsChanged && _generalConfig.Current.ManagedToolsRoot != null)
				{
					throw new InvalidOperationException("The managed tools folder was not reset.");
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is InvalidOperationException)
			{
				ManagedToolsRootError = "Unable to save the managed tools folder.";
				return;
			}

			ManagedToolsRoot = defaultRoot;
			ManagedToolsRootError = null;
		}

		internal bool TryApplyManagedToolsRoot(string selectedRoot)
		{
			int validationGeneration = Interlocked.Increment(ref _managedToolsRootValidationGeneration);
			(bool IsValid, string NormalizedRoot, string? Error) result = _validateManagedToolsRoot(selectedRoot);
			return validationGeneration == Volatile.Read(ref _managedToolsRootValidationGeneration)
				&& ApplyManagedToolsRootValidation(result.IsValid, result.NormalizedRoot, result.Error);
		}

		internal async Task<bool> TryApplyManagedToolsRootAsync(string selectedRoot)
		{
			int validationGeneration = Interlocked.Increment(ref _managedToolsRootValidationGeneration);
			await _managedToolsRootInitializationTask.ConfigureAwait(ConfigureAwaitOptions.ContinueOnCapturedContext | ConfigureAwaitOptions.SuppressThrowing);
			(bool IsValid, string NormalizedRoot, string? Error) result = await Task.Run(() => _validateManagedToolsRoot(selectedRoot));
			return validationGeneration == Volatile.Read(ref _managedToolsRootValidationGeneration)
				&& ApplyManagedToolsRootValidation(result.IsValid, result.NormalizedRoot, result.Error);
		}

		static (bool IsValid, string NormalizedRoot, string? Error) ValidateManagedToolsRoot(string selectedRoot)
		{
			bool isValid = ManagedToolStorage.TryValidateSelectedRoot(selectedRoot, null, out string normalizedRoot, out string? error);
			return (isValid, normalizedRoot, error);
		}

		bool ApplyManagedToolsRootValidation(bool isValid, string normalizedRoot, string? error)
		{
			if (!isValid)
			{
				ManagedToolsRootError = error;
				return false;
			}
			if (_generalConfig == null)
			{
				ManagedToolsRootError = "Managed tools settings are unavailable.";
				return false;
			}

			GeneralSettings current = _generalConfig.Current;
			GeneralSettings next = new GeneralSettings
			{
				Theme = current.Theme,
				ManagedToolsRoot = normalizedRoot,
				AlwaysUseGlobalManagedToolsRoot = current.AlwaysUseGlobalManagedToolsRoot,
			};

			try
			{
				bool settingsChanged = _generalConfig.UpdateSettings(next);
				if (!settingsChanged && !String.Equals(_generalConfig.Current.ManagedToolsRoot, normalizedRoot, StringComparison.Ordinal))
				{
					throw new InvalidOperationException("The managed tools folder was not persisted.");
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is InvalidOperationException)
			{
				ManagedToolsRootError = "Unable to save the managed tools folder.";
				return false;
			}

			ManagedToolsRoot = normalizedRoot;
			ManagedToolsRootError = null;
			return true;
		}

		public async Task CheckForToolUpdatesAsync()
		{
			if (IsCheckingForToolUpdates || _disposed)
			{
				return;
			}

			CancellationToken cancellationToken = _disposeCancellationSource.Token;
			IsCheckingForToolUpdates = true;
			HasToolUpdateError = false;
			ToolUpdateStatus = "Checking for tool updates...";
			try
			{
				_hordeClientProvider.ResetIfSessionExpired();
				ToolCatalogRefreshResult result = _toolCatalog == null
					? ToolCatalogRefreshResult.Unavailable
					: await _toolCatalog.RequestUpdateAsync(cancellationToken);
				HasToolUpdateError = result != ToolCatalogRefreshResult.Success;
				string? refreshError = _toolCatalog?.RefreshError;
				ToolUpdateStatus = result switch
				{
					ToolCatalogRefreshResult.Success => "Tool versions refreshed.",
					ToolCatalogRefreshResult.AuthenticationRequired => "Authentication required. Check the Horde Server connection and marketplace sign-in settings, then try again.",
					ToolCatalogRefreshResult.Unavailable => "No tool sources are available to check.",
					_ => !String.IsNullOrWhiteSpace(refreshError) ? refreshError : "Unable to refresh all tool sources. Check marketplace settings and the log in About, then try again.",
				};
				if (result == ToolCatalogRefreshResult.AuthenticationRequired && !String.IsNullOrWhiteSpace(refreshError))
				{
					ToolUpdateStatus += Environment.NewLine + refreshError;
				}
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				// Closing settings cancels only this page's wait, not the catalog refresh.
			}
			catch (OperationCanceledException)
			{
				HasToolUpdateError = true;
				ToolUpdateStatus = "Tool update check was cancelled. Try again.";
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Unable to complete the manual tool update check.");
				HasToolUpdateError = true;
				ToolUpdateStatus = "Unable to check for tool updates. View the log in About for details.";
			}
			finally
			{
				IsCheckingForToolUpdates = false;
			}
		}

		void RunConnectionTask(Func<CancellationToken, Task<ConnectionState>> innerTask)
		{
			if (_disposed)
			{
				return;
			}

			BackgroundTask<ConnectionState>? prevConnectTask = _connectTask;

			_connectTask = BackgroundTask.StartNew<ConnectionState>(async cancellationToken =>
			{
				if (prevConnectTask != null)
				{
					try
					{
						await prevConnectTask.DisposeAsync();
					}
					catch (OperationCanceledException)
					{
						// Ignore
					}
				}

				return await innerTask(cancellationToken);
			});
			_connectTask.Task?.ContinueWith(_ => Dispatcher.UIThread.Post(() => UpdateConnectionState()), TaskScheduler.Default);

			ServerStatus = "Connecting...";
			IsConnecting = true;
		}

		void UpdateConnectionState()
		{
			if (_disposed)
			{
				return;
			}

			if (_connectTask != null && (_connectTask.Task?.IsCompleted ?? true))
			{
				ConnectionState? connectionState = null;
				if (_connectTask.Task != null)
				{
					try
					{
						_connectTask.Task.TryGetResult(out connectionState);
					}
					catch (Exception ex)
					{
						connectionState = new ConnectionState(ServerUrl, $"Unable to connect: {ex.Message}");
					}
				}

				if(connectionState != null)
				{
					_lastAccessTokenState = ReadAccessTokenState();
					// A completed login may belong to an old server or a token that has since expired.
					if (connectionState.ServerUrl != _lastAccessTokenState.ServerUrl || connectionState.IsAuthenticationResult)
					{
						connectionState = _lastAccessTokenState;
					}

					ServerUrl = connectionState.ServerUrl;
					ServerStatus = connectionState.ServerStatus;
				}

				IsConnecting = false;

				_ = _connectTask.DisposeAsync().AsTask();
				_connectTask = null;
			}
		}

		ConnectionState ReadAccessTokenState()
		{
			using IHordeClientRef? clientRef = _hordeClientProvider.GetClientRef();
			return clientRef == null
				? ConnectionState.NoServerConfigured
				: new ConnectionState(clientRef.Client.ServerUrl.ToString(), clientRef.Client.HasValidAccessToken() ? AuthenticatedStatus : SignInRequiredStatus);
		}

		void OnAccessTokenStateChanged()
		{
			Dispatcher.UIThread.Post(UpdateAccessTokenState);
		}

		void UpdateAccessTokenState()
		{
			if (_disposed || IsConnecting)
			{
				return;
			}

			ConnectionState state = ReadAccessTokenState();
			if (state != _lastAccessTokenState)
			{
				_lastAccessTokenState = state;
				ServerUrl = state.ServerUrl;
				ServerStatus = state.ServerStatus;
			}
		}

		public void OpenServer()
			=> OpenBrowser(ServerUrl);

		public void RefreshConnection()
		{
			if (!_hordeClientProvider.ResetIfSessionExpired())
			{
				StartRefresh();
			}
		}

		public void StartRefresh()
		{
			if (!Dispatcher.UIThread.CheckAccess())
			{
				Dispatcher.UIThread.Post(StartRefresh);
				return;
			}

			if (_disposed)
			{
				return;
			}

			if (!_requestRefresh)
			{
				_requestRefresh = true;
				Dispatcher.UIThread.Post(() => UpdateRefresh());
			}
		}

		public void CancelRefresh()
			=> RunConnectionTask(_ => Task.FromResult<ConnectionState>(new ConnectionState(ServerUrl, "Cancelled")));

		void UpdateRefresh()
		{
			if (_disposed)
			{
				return;
			}

			if (_requestRefresh)
			{
				_requestRefresh = false;
				RunConnectionTask(HandleRefreshAsync);
			}
		}

		async Task<ConnectionState> HandleRefreshAsync(CancellationToken cancellationToken)
		{
			using IHordeClientRef? hordeClientRef = _hordeClientProvider.GetClientRef();
			if (hordeClientRef == null)
			{
				return ConnectionState.NoServerConfigured;
			}

			IHordeClient client = hordeClientRef.Client;
			try
			{
				string? accessToken = await client.GetAccessTokenAsync(true, cancellationToken);
				bool result = accessToken != null || client.HasValidAccessToken();
				if (!result)
				{
					ToolboxNotificationManager.PostNotification($"Connection Error: {client.ServerUrl.ToString()}", "Login Failed");
					return new ConnectionState(client.ServerUrl.ToString(), "Login failed", IsAuthenticationResult: true);
				}
				else if (!client.HasValidAccessToken())
				{
					ToolboxNotificationManager.PostNotification($"Connection Error: {client.ServerUrl.ToString()}", "Session expired");
					return new ConnectionState(client.ServerUrl.ToString(), "Session expired", IsAuthenticationResult: true);
				}
				else
				{
					cancellationToken.ThrowIfCancellationRequested();
					_toolCatalog?.RequestUpdate();
					return new ConnectionState(client.ServerUrl.ToString(), AuthenticatedStatus, IsAuthenticationResult: true);
				}
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception ex)
			{
				string message = ex.Message;
				message = message.Length > 100 ? message.Substring(0, 100) : message;

				// Make some connection errors more friendly
				string serverUrl = HordeOptions.GetDefaultServerUrl()?.ToString() ?? "Not Configured";
				if (message.Contains("party did not properly respond", StringComparison.OrdinalIgnoreCase) || message.Contains("actively refused it", StringComparison.OrdinalIgnoreCase))
				{
					message = $"Unable to reach the Horde Server: {serverUrl}";
				}

				ToolboxNotificationManager.PostNotification($"Connection Error", $"{message}");

				return new ConnectionState(hordeClientRef.Client.ServerUrl.ToString(), $"Connection failed: {ex.Message}");
			}
		}
		
		public async Task ConfigureServerAsync()
		{
			string serverUrl = ServerUrl;

			TextBox serverUrlTextBox = new TextBox();
			serverUrlTextBox.Text = serverUrl;
			serverUrlTextBox.SelectionStart = serverUrl.Length;
			serverUrlTextBox.SelectionEnd = serverUrl.Length;

			FAContentDialog dialog = new FAContentDialog()
			{
				Title = "Connect to Server",
				Content = serverUrlTextBox,
				PrimaryButtonText = "Connect",
				CloseButtonText = "Cancel"
			};

			FAContentDialogResult result = await dialog.ShowAsync(_context.SettingsWindow);
			if (result == FAContentDialogResult.None)
			{
				return;
			}

			serverUrl = serverUrlTextBox.Text;

			try
			{
				Uri normalizedServerUrl = new Uri(serverUrl.Trim());
				HordeOptions.SetDefaultServerUrl(normalizedServerUrl);

				ServerUrl = normalizedServerUrl.ToString();
				ServerStatus = "Connecting...";

				_hordeClientProvider.Reset(); // Will trigger a call to StartRefresh()
			}
			catch (Exception ex)
			{
				ServerStatus = $"Error: {ex.Message}";
				RunConnectionTask(_ => Task.FromResult<ConnectionState>(new ConnectionState(ServerUrl, ServerStatus)));
			}
		}

		static void OpenBrowser(string url)
		{
			if (OperatingSystem.IsWindows())
			{
				string escapedUrl = url.Replace("&", "^&", StringComparison.Ordinal);
				Process.Start(new ProcessStartInfo("cmd", $"/c start {escapedUrl}") { CreateNoWindow = true });
			}
			else if (OperatingSystem.IsLinux())
			{
				Process.Start("xdg-open", url);
			}
			else if (OperatingSystem.IsMacOS())
			{
				Process.Start("open", url);
			}
		}
	}
}
