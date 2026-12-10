// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class PerforceConnectionViewModel : ObservableObject
	{
		readonly Action<PerforceConnectionViewModel> _remove;

		[ObservableProperty]
		string _serverAndPort;
		[ObservableProperty]
		string _userName;

		public PerforceConnectionViewModel(PerforceConnectionEntry connection, Action<PerforceConnectionViewModel> remove)
		{
			_serverAndPort = connection.ServerAndPort;
			_userName = connection.UserName;
			_remove = remove;
		}

		public void Remove() => _remove(this);
	}

	partial class PerforceSettingsViewModel : ObservableObject, IDisposable
	{
		readonly JsonConfig<PerforceConnectionSettings> _config;
		readonly IWorkspaceProfileLoading _profiles;
		readonly ILogger<PerforceSettingsViewModel> _logger;
		readonly PerforceSettings _defaults;
		readonly CancellationTokenSource _disposeCancellationSource = new CancellationTokenSource();
		bool _disposed;
		bool _saving;

		[ObservableProperty]
		bool _useDefaultConnection;
		[ObservableProperty]
		bool _isRefreshing;
		[ObservableProperty]
		string _status = String.Empty;
		[ObservableProperty]
		string? _error;
		[ObservableProperty]
		IReadOnlyList<ProjectContextDiscoveryStatus> _connectionStatuses = Array.Empty<ProjectContextDiscoveryStatus>();

		public ObservableCollection<PerforceConnectionViewModel> Connections { get; } = new ObservableCollection<PerforceConnectionViewModel>();
		public string DefaultConnection => $"{_defaults.ServerAndPort} ({_defaults.UserName})";

		public PerforceSettingsViewModel(JsonConfig<PerforceConnectionSettings> config, IWorkspaceProfileLoading profiles, ILogger<PerforceSettingsViewModel> logger, PerforceSettings? defaults = null)
		{
			_config = config;
			_profiles = profiles;
			_logger = logger;
			_defaults = defaults ?? new PerforceSettings(PerforceEnvironment.Default);
			_useDefaultConnection = config.Current.UseDefaultConnection;
			foreach (PerforceConnectionEntry connection in config.Current.Connections ?? new List<PerforceConnectionEntry>())
			{
				if (connection != null)
				{
					Connections.Add(CreateRow(connection));
				}
			}
			_profiles.OnWorkspaceProfileLoadingChanged += OnDiscoveryChanged;
			UpdateStatus();
		}

		PerforceConnectionViewModel CreateRow(PerforceConnectionEntry connection)
			=> new PerforceConnectionViewModel(connection, row => Connections.Remove(row));

		public void AddConnection()
			=> Connections.Add(CreateRow(new PerforceConnectionEntry { UserName = _defaults.UserName }));

		public async Task SaveAndRefreshAsync()
		{
			if (_saving || _disposed)
			{
				return;
			}
			PerforceConnectionSettings settings = new PerforceConnectionSettings
			{
				UseDefaultConnection = UseDefaultConnection,
				Connections = Connections.Select(row => new PerforceConnectionEntry { ServerAndPort = row.ServerAndPort?.Trim() ?? String.Empty, UserName = row.UserName?.Trim() ?? String.Empty }).ToList()
			};
			IReadOnlyList<PerforceConnectionEntry> effectiveConnections = settings.GetConnections(_defaults);
			Error = effectiveConnections.Count == 0 ? "Add a connection or use the default connection." : effectiveConnections.Select(connection => connection.Validate()).FirstOrDefault(error => error != null);
			if (Error != null)
			{
				return;
			}
			try
			{
				_saving = true;
				IsRefreshing = true;
				_config.UpdateSettings(settings);
				await _profiles.RefreshWorkspaceProfilesAsync(_disposeCancellationSource.Token);
			}
			catch (OperationCanceledException) when (_disposed)
			{
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to save Perforce connections or refresh workspaces");
				Error = "Unable to save connections or refresh workspaces. See the log for details.";
			}
			finally
			{
				_saving = false;
				if (!_disposed)
				{
					UpdateStatus();
				}
			}
		}

		void OnDiscoveryChanged()
		{
			if (Dispatcher.UIThread.CheckAccess())
			{
				UpdateStatus();
			}
			else
			{
				Dispatcher.UIThread.Post(UpdateStatus);
			}
		}

		void UpdateStatus()
		{
			if (_disposed)
			{
				return;
			}
			ProjectContextSnapshot snapshot = _profiles.WorkspaceSnapshot;
			IsRefreshing = _saving || _profiles.IsLoadingWorkspaceProfiles;
			ConnectionStatuses = snapshot.Statuses;
			Status = IsRefreshing ? "Discovering workspaces..."
				: snapshot.Statuses.Count == 0 ? "Refresh workspaces to check these connections."
				: !snapshot.IsComplete ? "Discovery incomplete. Available cached profiles are retained for these connections."
				: $"{snapshot.Contexts.Count} project contexts found.";
		}

		public void Dispose()
		{
			_disposed = true;
			_profiles.OnWorkspaceProfileLoadingChanged -= OnDiscoveryChanged;
			_disposeCancellationSource.Cancel();
			_disposeCancellationSource.Dispose();
		}
	}
}
