// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Text.RegularExpressions;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using CommunityToolkit.Mvvm.ComponentModel;

namespace UnrealToolbox
{
	partial class ToolExtensionItemViewModel : ObservableObject, IDisposable
	{
		enum ToolExtensionActionKind
		{
			None,
			InstallExtension,
			UpdateExtension,
			ReinstallExtension,
			InstallHost,
			UninstallExtension,
		}

		static readonly SolidColorBrush s_readyBrush = new SolidColorBrush(Color.Parse("#107C10"));
		static readonly SolidColorBrush s_readyToInstallBrush = new SolidColorBrush(Color.Parse("#7C3AED"));
		static readonly SolidColorBrush s_unknownBrush = new SolidColorBrush(Color.Parse("#605E5C"));
		static readonly SolidColorBrush s_warningBrush = new SolidColorBrush(Color.Parse("#CA5010"));
		static readonly SolidColorBrush s_errorBrush = new SolidColorBrush(Color.Parse("#D13438"));
		static readonly SolidColorBrush s_busyBrush = new SolidColorBrush(Color.Parse("#CA5010"));

		readonly ToolExtensionInfo _extension;
		readonly IToolExtensionManager _manager;
		readonly IToolboxTelemetry? _telemetry;
		readonly ToolboxTelemetryEventBuilder? _telemetryEventBuilder;
		readonly ToolExtensionHostInfo? _hostInfo;
		readonly string _defaultDetailText;
		readonly string _defaultHostDetailText;
		readonly string? _copyLinkText;
		readonly bool _shouldRefreshState;
		CancellationTokenSource _stateCancellationSource = new CancellationTokenSource();
		ToolExtensionActionKind _actionKind;
		bool _isActionRunning;
		bool _hasStartedStateRefresh;
		string? _authenticationDisplayName;

		public ToolExtensionItemViewModel(ToolExtensionInfo extension, IToolExtensionManager manager, IToolboxTelemetry? telemetry = null, ToolboxTelemetryEventBuilder? telemetryEventBuilder = null)
		{
			_extension = extension;
			_manager = manager;
			_telemetry = telemetry;
			_telemetryEventBuilder = telemetryEventBuilder;
			_hostInfo = manager.GetHostInfo(extension);

			ExtensionName = FormatDisplayName(extension.DisplayName);
			ToolName = FormatDisplayName(extension.ToolName);
			HostKey = String.IsNullOrWhiteSpace(_hostInfo?.Host) ? extension.Host : _hostInfo!.Host;
			HostLabel = FormatDisplayName(_hostInfo?.DisplayName ?? FormatToken(extension.Host));
			KindLabel = FormatToken(extension.Kind);
			PolicyText = FormatToken(extension.Policy);
			ManagementText = FormatToken(extension.Management);
			_defaultDetailText = CreateDetailText(extension);
			_defaultHostDetailText = CreateDetailText(extension, includeDescription: false);
			TooltipDescription = NormalizeTooltipText(extension.Description);
			TooltipMetadataText = CreateTooltipMetadataText(extension);
			_copyLinkText = CreateCopyLinkText(extension);
			VersionText = CreateVersionText(extension);
			DetailText = _defaultDetailText;
			UpdateIconImage(extension, _hostInfo);
			UpdateHostIconImage(_hostInfo);
			_shouldRefreshState = ShouldRefreshState(extension, manager);
			StatusText = CreateStatusText(extension, manager);
			StatusBrush = CreateStatusBrush(StatusText);
			ActionText = CreateActionText(extension, manager);
			_actionKind = CreateInitialActionKind(extension, manager);
			ShowAction = !String.IsNullOrWhiteSpace(ActionText);
			IsActionEnabled = _actionKind != ToolExtensionActionKind.None;
		}

		public string ExtensionName { get; }
		public string ToolName { get; }
		public string HostKey { get; }
		public string HostLabel { get; }
		public string KindLabel { get; }
		public string? Category => _extension.Category;
		public string AuthorName => NormalizeTooltipText(_extension.AuthorName);
		public string AuthorEmail => NormalizeTooltipText(_extension.AuthorEmail);
		internal string? PackageSourceUrl => _extension.PackageSourceUrl;
		internal string? PackageSourceRef => _extension.PackageSourceRef;
		public IReadOnlyList<string> Keywords => _extension.Keywords;
		public string PolicyText { get; }
		public string ManagementText { get; }
		public string VersionText { get; }
		public string TooltipDescription { get; }
		public string TooltipMetadataText { get; }
		public ToolExtensionHostInfo? HostInfo => _hostInfo;
		public string ExtensionIdText => _extension.Id;
		public string? CopyLinkText => _copyLinkText;
		public bool ShowVersionText => !String.IsNullOrWhiteSpace(VersionText);
		public bool ShowTooltipMetadata => !String.IsNullOrWhiteSpace(TooltipMetadataText);
		public string HostDetailText => String.Equals(DetailText, _defaultDetailText, StringComparison.Ordinal) ? _defaultHostDetailText : DetailText;
		public bool ShowManageInstall => !_isActionRunning && _actionKind == ToolExtensionActionKind.InstallExtension && _manager.CanInstall(_extension);
		public bool ShowManageUpdate => !_isActionRunning && _actionKind == ToolExtensionActionKind.UpdateExtension && _manager.CanInstall(_extension);
		public bool ShowManageReinstall => !_isActionRunning && _actionKind == ToolExtensionActionKind.ReinstallExtension && _manager.CanInstall(_extension);
		public bool ShowManageOpenSetup => !_isActionRunning && _actionKind == ToolExtensionActionKind.InstallHost && _manager.CanInstallHost(_extension);
		public bool ShowManageUninstall => !_isActionRunning && MatchesInstalledFilter && _manager.CanUninstall(_extension);
		public bool ShowManageRefreshStatus => !_isActionRunning && _shouldRefreshState;
		public bool ShowManageCopyLink => !String.IsNullOrWhiteSpace(_copyLinkText);
		public bool ShowActionProgress => _isActionRunning;
		public bool ShowInstallActionIcon => !ShowActionProgress && ShowAction && _actionKind == ToolExtensionActionKind.InstallExtension && ActionText.Equals("Install", StringComparison.OrdinalIgnoreCase);
		public bool ShowUpdateActionIcon => !ShowActionProgress && ShowAction && _actionKind == ToolExtensionActionKind.UpdateExtension && ActionText.Equals("Update", StringComparison.OrdinalIgnoreCase);
		public bool ShowUninstallActionIcon => ShowManageUninstall && !ShowAction;
		public bool ShowActionText => ShowAction && !ShowActionProgress && !ShowInstallActionIcon && !ShowUpdateActionIcon;
		public string AccessibleActionName => ShowManageReinstall && ActionText.Equals("Reinstall", StringComparison.Ordinal) ? "Reinstall extension" : ActionText;

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(HostDetailText))]
		string _detailText = String.Empty;

		[ObservableProperty]
		Bitmap? _iconImage;

		[ObservableProperty]
		Bitmap? _hostIconImage;

		[ObservableProperty]
		bool _showIcon;

		[ObservableProperty]
		bool _showExtensionIcon;

		[ObservableProperty]
		bool _showHostIcon;

		public bool ShowHostLabel => !ShowHostIcon;

		[ObservableProperty]
		bool _showFallbackIcon;

		public bool ShowAvatar => ShowIcon || ShowFallbackIcon;

		[ObservableProperty]
		string _statusText = String.Empty;

		[ObservableProperty]
		IBrush _statusBrush = s_unknownBrush;

		[ObservableProperty]
		string _actionText = String.Empty;

		[ObservableProperty]
		bool _showAction;

		[ObservableProperty]
		bool _isActionEnabled;

		[ObservableProperty]
		bool _matchesInstalledFilter;

		public void Dispose()
		{
			_stateCancellationSource.Cancel();
			_stateCancellationSource.Dispose();
			Bitmap? oldIconImage = IconImage;
			Bitmap? oldHostIconImage = HostIconImage;
			IconImage = null;
			HostIconImage = null;
			ShowIcon = false;
			ShowExtensionIcon = false;
			ShowHostIcon = false;
			ShowFallbackIcon = false;
			oldIconImage?.Dispose();
			oldHostIconImage?.Dispose();
		}

		public void EnsureStateRefreshStarted()
		{
			if (!_shouldRefreshState || _hasStartedStateRefresh || _isActionRunning || _authenticationDisplayName != null)
			{
				return;
			}

			BeginStateRefresh();
		}

		public void RefreshStatusAsync()
		{
			_manager.InvalidateStateCache();
			RefreshStatusFromSharedCache();
		}

		public void RefreshStatusFromSharedCache()
		{
			if (!_shouldRefreshState || _isActionRunning || _authenticationDisplayName != null)
			{
				return;
			}

			ResetStateRefreshCancellation();
			_hasStartedStateRefresh = false;
			BeginStateRefresh();
		}

		void BeginStateRefresh()
		{
			_hasStartedStateRefresh = true;
			StatusText = "Checking";
			StatusBrush = CreateStatusBrush(StatusText);
			ActionText = String.Empty;
			ShowAction = false;
			IsActionEnabled = false;
			_actionKind = ToolExtensionActionKind.None;
			RaiseManagePropertiesChanged();
			_ = RefreshStateAsync(_stateCancellationSource.Token);
		}

		public void InstallAsync()
		{
			if (!IsActionEnabled)
			{
				return;
			}

			RunActionAsync(_actionKind);
		}

		public void UpdateAsync()
			=> RunActionAsync(ToolExtensionActionKind.UpdateExtension);

		public void ReinstallAsync()
			=> RunActionAsync(ToolExtensionActionKind.ReinstallExtension);

		public void UninstallAsync()
			=> RunActionAsync(ToolExtensionActionKind.UninstallExtension);

		public void OpenSetupAsync()
			=> RunActionAsync(ToolExtensionActionKind.InstallHost);

		async void RunActionAsync(ToolExtensionActionKind actionKind)
		{
			if (_isActionRunning || !CanRunAction(actionKind))
			{
				return;
			}

			_isActionRunning = true;
			ResetStateRefreshCancellation();
			IsActionEnabled = false;
			Stopwatch stopwatch = Stopwatch.StartNew();
			bool success = false;
			ToolboxTelemetryErrorKind errorKind = ToolboxTelemetryErrorKind.Unknown;
			int? exitCode = null;
			string pendingText = actionKind switch
			{
				ToolExtensionActionKind.UpdateExtension => "Updating",
				ToolExtensionActionKind.ReinstallExtension => "Reinstalling",
				ToolExtensionActionKind.InstallHost => "Opening",
				ToolExtensionActionKind.UninstallExtension => "Uninstalling",
				_ => "Installing",
			};
			bool signingIn = _authenticationDisplayName != null && actionKind is ToolExtensionActionKind.InstallExtension
				or ToolExtensionActionKind.UpdateExtension or ToolExtensionActionKind.ReinstallExtension;
			StatusText = signingIn ? "Signing in" : pendingText;
			StatusBrush = s_busyBrush;
			ActionText = StatusText;
			DetailText = _defaultDetailText;
			_actionKind = actionKind;
			RaiseManagePropertiesChanged();

			try
			{
				ToolExtensionInstallResult result;
				if (signingIn)
				{
					result = await _manager.SignInAsync(_extension, CancellationToken.None);
					if (result.Success)
					{
						_authenticationDisplayName = null;
						StatusText = pendingText;
						ActionText = pendingText;
						result = await ExecuteActionAsync(actionKind);
					}
				}
				else
				{
					result = await ExecuteActionAsync(actionKind);
				}
				success = result.Success;
				errorKind = result.ErrorKind;
				exitCode = result.ExitCode;
				if (result.Success)
				{
					_authenticationDisplayName = null;
					if (actionKind == ToolExtensionActionKind.InstallHost)
					{
						ApplyState(ToolExtensionState.ProviderMissing(result.Message));
					}
					else if (actionKind == ToolExtensionActionKind.UninstallExtension)
					{
						ApplyState(ToolExtensionState.NotInstalled);
					}
					else
					{
						StatusText = "Installed";
						StatusBrush = s_readyBrush;
						ActionText = String.Empty;
						ShowAction = false;
						MatchesInstalledFilter = true;
						_actionKind = ToolExtensionActionKind.None;
						RaiseManagePropertiesChanged();
					}
				}
				else
				{
					_authenticationDisplayName = result.AuthenticationDisplayName ?? _authenticationDisplayName;
					StatusText = _authenticationDisplayName == null ? CreateFailureStatusText(actionKind) : "Sign-in required";
					StatusBrush = _authenticationDisplayName == null ? s_errorBrush : s_warningBrush;
					DetailText = CreateInstallFailureDetail(result.Message);
					ActionText = _authenticationDisplayName == null ? "Retry" : $"Sign in to {_authenticationDisplayName}";
					ShowAction = true;
					IsActionEnabled = true;
					MatchesInstalledFilter = IsInstalledPreservingFailure(actionKind);
					_actionKind = actionKind;
					RaiseManagePropertiesChanged();
				}
			}
			catch (OperationCanceledException ex)
			{
				success = false;
				errorKind = ex is TaskCanceledException ? ToolboxTelemetryErrorKind.Timeout : ToolboxTelemetryErrorKind.Cancelled;
				StatusText = _authenticationDisplayName == null ? CreateFailureStatusText(actionKind) : "Sign-in cancelled";
				StatusBrush = s_errorBrush;
				DetailText = CreateInstallFailureDetail(ex.Message);
				ActionText = _authenticationDisplayName == null ? "Retry" : $"Sign in to {_authenticationDisplayName}";
				ShowAction = true;
				IsActionEnabled = true;
				MatchesInstalledFilter = IsInstalledPreservingFailure(actionKind);
				_actionKind = actionKind;
				RaiseManagePropertiesChanged();
			}
			catch (Exception ex)
			{
				success = false;
				errorKind = ToolCatalog.ClassifyErrorKind(ex);
				StatusText = _authenticationDisplayName == null ? CreateFailureStatusText(actionKind) : "Sign-in failed";
				StatusBrush = s_errorBrush;
				DetailText = CreateInstallFailureDetail(ex.Message);
				ActionText = _authenticationDisplayName == null ? "Retry" : $"Sign in to {_authenticationDisplayName}";
				ShowAction = true;
				IsActionEnabled = true;
				MatchesInstalledFilter = IsInstalledPreservingFailure(actionKind);
				_actionKind = actionKind;
				RaiseManagePropertiesChanged();
			}
			finally
			{
				_isActionRunning = false;
				RaiseManagePropertiesChanged();
				stopwatch.Stop();
				RecordActionTelemetry(actionKind, success, stopwatch.ElapsedMilliseconds, errorKind, exitCode);
			}
		}

		Task<ToolExtensionInstallResult> ExecuteActionAsync(ToolExtensionActionKind actionKind)
			=> actionKind switch
			{
				ToolExtensionActionKind.InstallHost => _manager.InstallHostAsync(_extension, CancellationToken.None),
				ToolExtensionActionKind.UninstallExtension => _manager.UninstallAsync(_extension, CancellationToken.None),
				ToolExtensionActionKind.UpdateExtension => _manager.UpdateAsync(_extension, CancellationToken.None),
				_ => _manager.InstallAsync(_extension, CancellationToken.None),
			};

		public bool MatchesDefinition(ToolExtensionInfo extension)
		{
			return _extension.ToolId == extension.ToolId
				&& String.Equals(_extension.ToolName, extension.ToolName, StringComparison.Ordinal)
				&& Equals(_extension.ToolDir, extension.ToolDir)
				&& String.Equals(_extension.SourceName, extension.SourceName, StringComparison.Ordinal)
				&& String.Equals(_extension.Host, extension.Host, StringComparison.Ordinal)
				&& String.Equals(_extension.Kind, extension.Kind, StringComparison.Ordinal)
				&& String.Equals(_extension.Id, extension.Id, StringComparison.Ordinal)
				&& String.Equals(_extension.DisplayName, extension.DisplayName, StringComparison.Ordinal)
				&& String.Equals(_extension.Description, extension.Description, StringComparison.Ordinal)
				&& String.Equals(_extension.AuthorName, extension.AuthorName, StringComparison.Ordinal)
				&& String.Equals(_extension.AuthorEmail, extension.AuthorEmail, StringComparison.Ordinal)
				&& String.Equals(_extension.PackageSourceUrl, extension.PackageSourceUrl, StringComparison.Ordinal)
				&& String.Equals(_extension.PackageSourceRef, extension.PackageSourceRef, StringComparison.Ordinal)
				&& _extension.Keywords.SequenceEqual(extension.Keywords, StringComparer.Ordinal)
				&& String.Equals(_extension.RepositoryUrl, extension.RepositoryUrl, StringComparison.Ordinal)
				&& String.Equals(_extension.HomepageUrl, extension.HomepageUrl, StringComparison.Ordinal)
				&& String.Equals(_extension.License, extension.License, StringComparison.Ordinal)
				&& String.Equals(_extension.Category, extension.Category, StringComparison.Ordinal)
				&& String.Equals(_extension.Icon, extension.Icon, StringComparison.Ordinal)
				&& String.Equals(_extension.Policy, extension.Policy, StringComparison.Ordinal)
				&& String.Equals(_extension.Management, extension.Management, StringComparison.Ordinal)
				&& String.Equals(_extension.Version, extension.Version, StringComparison.Ordinal)
				&& String.Equals(_extension.Profile, extension.Profile, StringComparison.Ordinal)
				&& String.Equals(_extension.SourcePath, extension.SourcePath, StringComparison.Ordinal)
				&& String.Equals(_extension.SetupUrl, extension.SetupUrl, StringComparison.Ordinal)
				&& String.Equals(_extension.SupportUrl, extension.SupportUrl, StringComparison.Ordinal)
				&& ParametersEqual(_extension.Parameters, extension.Parameters);
		}

		static bool ParametersEqual(IReadOnlyDictionary<string, string> first, IReadOnlyDictionary<string, string> second)
		{
			return first.Count == second.Count
				&& first.All(pair => second.TryGetValue(pair.Key, out string? value) && String.Equals(pair.Value, value, StringComparison.Ordinal));
		}

		void RecordActionTelemetry(ToolExtensionActionKind actionKind, bool success, long durationMs, ToolboxTelemetryErrorKind errorKind, int? exitCode)
		{
			if (_telemetry == null || _telemetryEventBuilder == null)
			{
				return;
			}

			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["toolId"] = _extension.ToolId.ToString(),
				["extensionHost"] = _extension.Host,
				["extensionKind"] = _extension.Kind,
				["extensionId"] = _extension.Id,
				["extensionPolicy"] = _extension.Policy,
				["extensionManagement"] = _extension.Management,
				["extensionVersion"] = _extension.Version,
				["extensionActionKind"] = GetTelemetryActionKind(actionKind),
				["success"] = success,
				["durationMs"] = Math.Max(0, durationMs),
				["errorKind"] = errorKind,
			};
			if (exitCode.HasValue)
			{
				properties["exitCode"] = exitCode.Value;
			}

			_telemetry.Record(_telemetryEventBuilder.Create(ToolboxTelemetryEventNames.ToolExtensionActionCompleted, properties));
			if (!success)
			{
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
			}
		}

		static ToolboxTelemetryToolExtensionAction GetTelemetryActionKind(ToolExtensionActionKind actionKind)
		{
			return actionKind switch
			{
				ToolExtensionActionKind.InstallExtension => ToolboxTelemetryToolExtensionAction.InstallExtension,
				ToolExtensionActionKind.UpdateExtension => ToolboxTelemetryToolExtensionAction.UpdateExtension,
				ToolExtensionActionKind.ReinstallExtension => ToolboxTelemetryToolExtensionAction.ReinstallExtension,
				ToolExtensionActionKind.InstallHost => ToolboxTelemetryToolExtensionAction.InstallHost,
				ToolExtensionActionKind.UninstallExtension => ToolboxTelemetryToolExtensionAction.UninstallExtension,
				_ => ToolboxTelemetryToolExtensionAction.Unknown,
			};
		}

		async Task RefreshStateAsync(CancellationToken cancellationToken)
		{
			try
			{
				ToolExtensionState state = await _manager.GetStateAsync(_extension, cancellationToken);
				if (!cancellationToken.IsCancellationRequested)
				{
					ApplyState(state);
				}
			}
			catch (OperationCanceledException)
			{
			}
			catch
			{
				if (!cancellationToken.IsCancellationRequested)
				{
					ApplyState(ToolExtensionState.Unknown("State query failed."));
				}
			}
		}

		void ResetStateRefreshCancellation()
		{
			_stateCancellationSource.Cancel();
			_stateCancellationSource = new CancellationTokenSource();
		}

		bool CanRunAction(ToolExtensionActionKind actionKind)
		{
			return actionKind switch
			{
				ToolExtensionActionKind.InstallExtension => _manager.CanInstall(_extension),
				ToolExtensionActionKind.UpdateExtension => _manager.CanInstall(_extension),
				ToolExtensionActionKind.ReinstallExtension => _manager.CanInstall(_extension),
				ToolExtensionActionKind.InstallHost => _manager.CanInstallHost(_extension),
				ToolExtensionActionKind.UninstallExtension => _manager.CanUninstall(_extension),
				_ => false,
			};
		}

		static bool IsInstalledPreservingFailure(ToolExtensionActionKind actionKind)
			=> actionKind == ToolExtensionActionKind.UpdateExtension
				|| actionKind == ToolExtensionActionKind.ReinstallExtension
				|| actionKind == ToolExtensionActionKind.UninstallExtension;

		static string CreateDetailText(ToolExtensionInfo extension, bool includeDescription = true)
		{
			List<string> parts = new List<string>();
			if (String.Equals(extension.Kind, GhSkillToolExtensionOperations.Kind, StringComparison.OrdinalIgnoreCase))
			{
				if (includeDescription)
				{
					parts.Add("Skills only.");
				}
				if (extension.Parameters.GetValueOrDefault("scope", "user") == "project")
				{
					parts.Add($"Project: {extension.Parameters.GetValueOrDefault("projectRoot", "Select a project directory")}");
				}
			}
			if (includeDescription && !String.IsNullOrWhiteSpace(extension.Description))
			{
				parts.Add(extension.Description!);
			}
			if (!String.IsNullOrWhiteSpace(extension.Profile))
			{
				parts.Add($"Profile {extension.Profile}");
			}
			if (parts.Count == 0 && includeDescription)
			{
				parts.Add($"Declared by {FormatDisplayName(extension.ToolName)}");
			}
			return String.Join("  |  ", parts);
		}

		static string CreateTooltipMetadataText(ToolExtensionInfo extension)
		{
			List<string> rows = new List<string>();
			AddTooltipMetadataRow(rows, "Author", extension.AuthorName);
			AddTooltipMetadataRow(rows, "Email", extension.AuthorEmail);
			AddTooltipMetadataRow(rows, "Package URL", extension.PackageSourceUrl);
			AddTooltipMetadataRow(rows, "Package ref", extension.PackageSourceRef);
			AddTooltipMetadataRow(rows, "Keywords", String.Join(", ", extension.Keywords.Where(keyword => !String.IsNullOrWhiteSpace(keyword)).Select(keyword => keyword.Trim())));
			AddTooltipMetadataRow(rows, "Repository", extension.RepositoryUrl);
			AddTooltipMetadataRow(rows, "Homepage", extension.HomepageUrl);
			AddTooltipMetadataRow(rows, "License", extension.License);
			AddTooltipMetadataRow(rows, "Category", extension.Category);
			return String.Join(Environment.NewLine, rows);
		}

		static void AddTooltipMetadataRow(List<string> rows, string label, string? value)
		{
			string normalizedValue = NormalizeTooltipText(value);
			if (!String.IsNullOrWhiteSpace(normalizedValue))
			{
				rows.Add($"{label}: {normalizedValue}");
			}
		}

		static string NormalizeTooltipText(string? value)
			=> value?.ReplaceLineEndings(" ").Trim() ?? String.Empty;

		static string CreateVersionText(ToolExtensionInfo extension)
			=> String.IsNullOrWhiteSpace(extension.Version) ? String.Empty : $"Version {extension.Version}";

		static string? CreateCopyLinkText(ToolExtensionInfo extension)
		{
			if (!String.IsNullOrWhiteSpace(extension.SupportUrl))
			{
				return extension.SupportUrl;
			}
			if (!String.IsNullOrWhiteSpace(extension.SetupUrl))
			{
				return extension.SetupUrl;
			}
			if (extension.Parameters.TryGetValue("marketplaceUrl", out string? marketplaceUrl) && !String.IsNullOrWhiteSpace(marketplaceUrl))
			{
				return marketplaceUrl;
			}
			return null;
		}

		static string CreateInstallFailureDetail(string message)
			=> String.IsNullOrWhiteSpace(message) ? "Install failed. Check Toolbox logs for details." : message;

		static string CreateFailureStatusText(ToolExtensionActionKind actionKind)
		{
			return actionKind switch
			{
				ToolExtensionActionKind.UpdateExtension => "Update failed",
				ToolExtensionActionKind.ReinstallExtension => "Reinstall failed",
				ToolExtensionActionKind.InstallHost => "Setup failed",
				ToolExtensionActionKind.UninstallExtension => "Uninstall failed",
				_ => "Install failed",
			};
		}

		void UpdateIconImage(ToolExtensionInfo extension, ToolExtensionHostInfo? hostInfo)
		{
			Bitmap? iconImage = ToolExtensionIconResolver.TryCreateIcon(extension, hostInfo, out bool hasExtensionIcon);
			IconImage = iconImage;
			ShowIcon = iconImage != null;
			ShowExtensionIcon = hasExtensionIcon;
			ShowFallbackIcon = iconImage == null;
		}

		void UpdateHostIconImage(ToolExtensionHostInfo? hostInfo)
		{
			Bitmap? hostIconImage = ToolExtensionIconResolver.TryCreateHostIcon(hostInfo);
			HostIconImage = hostIconImage;
			ShowHostIcon = hostIconImage != null;
		}

		static string CreateStatusText(ToolExtensionInfo extension, IToolExtensionManager manager)
		{
			if (String.IsNullOrWhiteSpace(extension.Host) || String.IsNullOrWhiteSpace(extension.Kind) || String.IsNullOrWhiteSpace(extension.Id))
			{
				return "Invalid";
			}

			string management = extension.Management.Trim();
			if (management.Equals("install", StringComparison.OrdinalIgnoreCase) && manager.CanInstall(extension))
			{
				return "Ready to install";
			}
			if (management.Equals("informational", StringComparison.OrdinalIgnoreCase))
			{
				return "Available";
			}
			if (management.Equals("guide", StringComparison.OrdinalIgnoreCase))
			{
				return String.IsNullOrWhiteSpace(extension.SetupUrl) ? "Guide" : "Guide available";
			}
			return "Unknown";
		}

		void ApplyState(ToolExtensionState state)
		{
			switch (state.Kind)
			{
				case ToolExtensionStateKind.Invalid:
					StatusText = "Invalid";
					ActionText = String.Empty;
					IsActionEnabled = false;
					MatchesInstalledFilter = false;
					_actionKind = ToolExtensionActionKind.None;
					break;
				case ToolExtensionStateKind.ProviderUnavailable:
					StatusText = "Unsupported";
					ActionText = String.Empty;
					IsActionEnabled = false;
					MatchesInstalledFilter = false;
					_actionKind = ToolExtensionActionKind.None;
					break;
				case ToolExtensionStateKind.ProviderMissing:
					ToolExtensionHostInfo? hostInfo = _manager.GetHostInfo(_extension);
					StatusText = CreateProviderMissingStatusText(state, hostInfo);
					ActionText = _manager.CanInstallHost(_extension) ? CreateHostSetupActionText(_extension, hostInfo) : String.Empty;
					IsActionEnabled = !String.IsNullOrWhiteSpace(ActionText);
					MatchesInstalledFilter = false;
					_actionKind = IsActionEnabled ? ToolExtensionActionKind.InstallHost : ToolExtensionActionKind.None;
					break;
				case ToolExtensionStateKind.NotInstalled:
					StatusText = "Ready to install";
					ActionText = "Install";
					IsActionEnabled = true;
					MatchesInstalledFilter = false;
					_actionKind = ToolExtensionActionKind.InstallExtension;
					break;
				case ToolExtensionStateKind.Installed:
					StatusText = "Installed";
					ActionText = String.Empty;
					IsActionEnabled = false;
					MatchesInstalledFilter = true;
					_actionKind = ToolExtensionActionKind.None;
					break;
				case ToolExtensionStateKind.UpdateAvailable:
					StatusText = "Ready to update";
					ActionText = "Update";
					IsActionEnabled = true;
					MatchesInstalledFilter = true;
					_actionKind = ToolExtensionActionKind.UpdateExtension;
					break;
				case ToolExtensionStateKind.ReinstallAvailable:
					StatusText = "Ready to reinstall";
					ActionText = "Reinstall";
					IsActionEnabled = true;
					MatchesInstalledFilter = true;
					_actionKind = ToolExtensionActionKind.ReinstallExtension;
					break;
				default:
					StatusText = "Unknown";
					ActionText = _manager.CanInstall(_extension) ? "Install" : String.Empty;
					IsActionEnabled = _manager.CanInstall(_extension);
					MatchesInstalledFilter = false;
					_actionKind = IsActionEnabled ? ToolExtensionActionKind.InstallExtension : ToolExtensionActionKind.None;
					break;
			}

			DetailText = state.Kind == ToolExtensionStateKind.Unknown && !String.IsNullOrWhiteSpace(state.Message) ? state.Message : _defaultDetailText;
			StatusBrush = CreateStatusBrush(StatusText);
			ShowAction = !String.IsNullOrWhiteSpace(ActionText);
			RaiseManagePropertiesChanged();
		}

		static SolidColorBrush CreateStatusBrush(string statusText)
		{
			if (statusText.Equals("Ready to install", StringComparison.OrdinalIgnoreCase))
			{
				return s_readyToInstallBrush;
			}
			if (statusText.Equals("Available", StringComparison.OrdinalIgnoreCase)
				|| statusText.Equals("Guide available", StringComparison.OrdinalIgnoreCase)
				|| statusText.Equals("Installed", StringComparison.OrdinalIgnoreCase))
			{
				return s_readyBrush;
			}
			if (statusText.Equals("Invalid", StringComparison.OrdinalIgnoreCase))
			{
				return s_errorBrush;
			}
			if (statusText.Equals("Unknown", StringComparison.OrdinalIgnoreCase))
			{
				return s_unknownBrush;
			}
			if (statusText.Equals("Checking", StringComparison.OrdinalIgnoreCase))
			{
				return s_busyBrush;
			}
			return s_warningBrush;
		}

		static bool ShouldRefreshState(ToolExtensionInfo extension, IToolExtensionManager manager)
			=> String.Equals(extension.Management, "install", StringComparison.OrdinalIgnoreCase) && manager.CanInstall(extension);

		static ToolExtensionActionKind CreateInitialActionKind(ToolExtensionInfo extension, IToolExtensionManager manager)
		{
			if (manager.CanInstall(extension))
			{
				return ToolExtensionActionKind.InstallExtension;
			}
			if (IsManagement(extension, "guide") && manager.CanInstallHost(extension))
			{
				return ToolExtensionActionKind.InstallHost;
			}
			return ToolExtensionActionKind.None;
		}

		static string CreateActionText(ToolExtensionInfo extension, IToolExtensionManager manager)
		{
			if (manager.CanInstall(extension))
			{
				return "Install";
			}
			if (IsManagement(extension, "guide") && manager.CanInstallHost(extension))
			{
				return "Open guide";
			}
			if (IsManagement(extension, "install"))
			{
				return String.Empty;
			}
			return String.Empty;
		}

		static string CreateProviderMissingStatusText(ToolExtensionState state, ToolExtensionHostInfo? hostInfo)
		{
			if (!String.IsNullOrWhiteSpace(hostInfo?.MissingStatusText))
			{
				return hostInfo!.MissingStatusText;
			}
			if (!String.IsNullOrWhiteSpace(state.Message))
			{
				return state.Message;
			}
			return "Host unavailable";
		}

		static string CreateHostSetupActionText(ToolExtensionInfo extension, ToolExtensionHostInfo? hostInfo)
		{
			if (!String.IsNullOrWhiteSpace(hostInfo?.InstallActionText))
			{
				return hostInfo!.InstallActionText;
			}
			return String.IsNullOrWhiteSpace(extension.SetupUrl) ? String.Empty : "Open setup";
		}

		static bool IsManagement(ToolExtensionInfo extension, string management)
			=> extension.Management.Trim().Equals(management, StringComparison.OrdinalIgnoreCase);

		partial void OnShowIconChanged(bool value)
			=> OnPropertyChanged(nameof(ShowAvatar));

		partial void OnShowFallbackIconChanged(bool value)
			=> OnPropertyChanged(nameof(ShowAvatar));

		partial void OnShowHostIconChanged(bool value)
			=> OnPropertyChanged(nameof(ShowHostLabel));

		partial void OnActionTextChanged(string value)
			=> RaiseActionDisplayPropertiesChanged();

		partial void OnShowActionChanged(bool value)
			=> RaiseActionDisplayPropertiesChanged();

		partial void OnMatchesInstalledFilterChanged(bool value)
		{
			OnPropertyChanged(nameof(ShowManageUninstall));
			OnPropertyChanged(nameof(ShowUninstallActionIcon));
		}

		void RaiseActionDisplayPropertiesChanged()
		{
			OnPropertyChanged(nameof(AccessibleActionName));
			OnPropertyChanged(nameof(ShowActionProgress));
			OnPropertyChanged(nameof(ShowInstallActionIcon));
			OnPropertyChanged(nameof(ShowUpdateActionIcon));
			OnPropertyChanged(nameof(ShowUninstallActionIcon));
			OnPropertyChanged(nameof(ShowActionText));
		}

		void RaiseManagePropertiesChanged()
		{
			RaiseActionDisplayPropertiesChanged();
			OnPropertyChanged(nameof(ShowManageInstall));
			OnPropertyChanged(nameof(ShowManageUpdate));
			OnPropertyChanged(nameof(ShowManageReinstall));
			OnPropertyChanged(nameof(ShowManageOpenSetup));
			OnPropertyChanged(nameof(ShowManageUninstall));
			OnPropertyChanged(nameof(ShowManageRefreshStatus));
			OnPropertyChanged(nameof(ShowManageCopyLink));
		}

		static string FormatDisplayName(string value)
			=> String.IsNullOrWhiteSpace(value) ? "Unnamed extension" : value;

		static string FormatToken(string value)
		{
			if (String.IsNullOrWhiteSpace(value))
			{
				return "Unknown";
			}

			string withSpaces = Regex.Replace(value.Trim(), "([a-z])([A-Z])", "$1 $2");
			return Char.ToUpperInvariant(withSpaces[0]) + withSpaces.Substring(1);
		}
	}
}
