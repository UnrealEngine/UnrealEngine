// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>Edits workspace and tool input for the deploy leg.</summary>
sealed partial class DeployLegViewModel : ObservableObject, ILegEditor
{
	/// <summary>How long the workspace-loading skeleton is held, so a fast query doesn't flicker it on and off.</summary>
	const int WorkspaceLoadingFloorMs = 400;

	/// <summary>The context key carrying the confirmed Perforce server address (<c>P4PORT</c>).</summary>
	internal const string PortKey = DeployLeg.PortKey;

	/// <summary>The context key carrying the confirmed Perforce user (<c>P4USER</c>).</summary>
	internal const string UserKey = DeployLeg.UserKey;

	/// <summary>The context key carrying the confirmed Perforce client/workspace name (<c>P4CLIENT</c>).</summary>
	internal const string ClientKey = DeployLeg.ClientKey;

	/// <summary>The context key carrying the confirmed workspace root directory.</summary>
	internal const string RootKey = DeployLeg.RootKey;

	readonly IP4WorkspaceProvider _workspaceProvider;
	readonly ILogger<DeployLegViewModel> _logger;
	CancellationToken _formCancellation;
	bool _workspacesRequested;
	bool _refreshingWorkspaceList;
	bool _applyingWorkspace;
	bool _reloadWorkspaces;
	bool _preserveReloadConnection;
	int _workspaceDraftRevision;
	StringComparison _workspaceNameComparison = StringComparison.Ordinal;

	public IReadOnlyList<PerforceConnectionEntry> Connections { get; }

	[ObservableProperty]
	PerforceConnectionEntry? _selectedConnection;

	// Unset = null (genuinely undefined until provided, or seeded from the ambient P4 environment); the field
	// hint lives in the view's placeholder, not the data.
	[ObservableProperty]
	string? _port;

	[ObservableProperty]
	string? _user;

	[ObservableProperty]
	string? _targetStream;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(IsReusingWorkspace))]
	[NotifyPropertyChangedFor(nameof(IsChangingWorkspaceStream))]
	[NotifyPropertyChangedFor(nameof(IsWorkspaceReuseBlocked))]
	[NotifyPropertyChangedFor(nameof(WorkspaceReuseTitle))]
	[NotifyPropertyChangedFor(nameof(WorkspaceReuseMessage))]
	[NotifyPropertyChangedFor(nameof(CurrentWorkspaceStream))]
	P4WorkspaceValidation? _workspaceCheck;

	public bool IsReusingWorkspace => WorkspaceCheck?.Workspace != null;
	public bool IsChangingWorkspaceStream => WorkspaceCheck?.Workspace is P4Workspace workspace
		&& !string.Equals(workspace.Stream ?? "", TargetStream ?? "", WorkspaceCheck.StreamComparison);
	public bool IsWorkspaceReuseBlocked => WorkspaceCheck?.HasOpenedFiles == true;
	public string CurrentWorkspaceStream => WorkspaceCheck?.Workspace?.Stream ?? "No stream (classic workspace)";
	public string TargetWorkspaceStream => string.IsNullOrEmpty(TargetStream) ? "No stream (classic workspace)" : TargetStream;
	public string WorkspaceReuseTitle => IsWorkspaceReuseBlocked ? "Resolve opened files before switching"
		: IsChangingWorkspaceStream ? "This workspace will change streams" : "This workspace will be reused";
	public string WorkspaceReuseMessage => IsWorkspaceReuseBlocked
		? "This workspace has opened files. Submit them, or shelve and then revert them, before switching streams. You can also choose another workspace."
		: IsChangingWorkspaceStream
			? "Onboard will switch this workspace to the target stream and update its contents. Local files may be replaced, moved or removed."
			: "Onboard will update its contents to match this boarding pass. Local files may be replaced, moved or removed.";

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(IsValid))]
	[NotifyPropertyChangedFor(nameof(ValidationMessage))]
	string? _client;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(IsValid))]
	[NotifyPropertyChangedFor(nameof(ValidationMessage))]
	string? _root;

	/// <summary>
	/// The Horde tool id to run, seeded from the persisted setting. Platform/variant is baked into the id (Horde has no
	/// separate variant axis), so this is the whole tool identity alongside <see cref="PinnedDeploymentId"/>.
	/// </summary>
	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(IsValid))]
	string _toolId;

	/// <summary>The pinned Horde deployment id, or null for the latest deployment.</summary>
	[ObservableProperty]
	string? _pinnedDeploymentId;

	/// <summary>Which workspace-root input is active: 0 = Path, 1 = Workspace.</summary>
	[ObservableProperty]
	int _workspaceTabIndex;

	/// <summary>This machine's Perforce workspaces (empty until the query resolves, or if it found none).</summary>
	public ObservableCollection<P4Workspace> Workspaces { get; } = new ObservableCollection<P4Workspace>();

	public bool HasWorkspaces => Workspaces.Count > 0;

	// True while the (real) Perforce workspace query is in flight — drives the loading skeleton, suppresses the
	// "no workspaces" copy so it can't flash before the list resolves, and holds the manual refresh to one query.
	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(ShowWorkspaceSkeleton))]
	[NotifyPropertyChangedFor(nameof(ShowNoWorkspaces))]
	[NotifyPropertyChangedFor(nameof(CanRefreshWorkspaces))]
	[NotifyCanExecuteChangedFor(nameof(RefreshWorkspacesCommand))]
	bool _isLoadingWorkspaces;

	public bool ShowWorkspaceSkeleton => IsLoadingWorkspaces && !HasWorkspaces;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(ShowNoWorkspaces))]
	string? _workspaceRefreshMessage;

	[ObservableProperty]
	string? _workspaceSource;

	// The "no workspaces" copy shows only once the query has resolved to an empty list — never mid-load.
	public bool ShowNoWorkspaces => !HasWorkspaces && !IsLoadingWorkspaces && WorkspaceRefreshMessage == null;

	/// <summary>Whether a workspace query can start — one at a time; disables the refresh button while one runs.</summary>
	public bool CanRefreshWorkspaces => !IsLoadingWorkspaces;

	[ObservableProperty]
	P4Workspace? _selectedWorkspace;

	public DeployLegViewModel(
		IP4WorkspaceProvider workspaceProvider,
		JsonConfig<UnrealOnboardSettings> store,
		IPerforceEnvironment environment,
		ILogger<DeployLegViewModel> logger,
		JsonConfig<PerforceConnectionSettings>? connections = null)
	{
		_workspaceProvider = workspaceProvider;
		_logger = logger;

		UnrealOnboardSettings settings = store.Current;
		_toolId = settings.DeployToolId;
		_pinnedDeploymentId = settings.DeployToolPinnedDeploymentId;
		_port = environment.GetValue("P4PORT");
		_user = new PerforceSettings(environment).UserName;
		_client = environment.GetValue("P4CLIENT");
		Connections = (connections?.Current ?? new PerforceConnectionSettings()).GetConnections(new PerforceSettings(environment))
			.Where(connection => connection.Validate() == null).ToArray();
	}

#pragma warning disable CA1822 // Avalonia reads this label from the editor instance.
	/// <summary>Short label for this leg's form section.</summary>
	public string Title => "Deploy";
#pragma warning restore CA1822

	internal void LogFolderPickerFailure(Exception ex)
		=> _logger.LogWarning(ex, "Unable to open the workspace root folder picker.");

	/// <summary>Whether the section holds enough to run — gates the flight plan's Confirm.</summary>
	public bool IsValid => WorkspaceValidation.Validate(Client, Root) == null && ConnectionValidationMessage == null && SelectedWorkspaceMatches
		&& !string.IsNullOrWhiteSpace(ToolId);

	public bool IsInputProperty(string? propertyName) => string.IsNullOrEmpty(propertyName)
		|| propertyName is nameof(Port) or nameof(User) or nameof(Client) or nameof(Root) or nameof(SelectedWorkspace) or nameof(TargetStream) or nameof(ToolId) or nameof(PinnedDeploymentId);

	string? ConnectionValidationMessage => string.IsNullOrWhiteSpace(Port)
		? "Enter a Perforce server or select a workspace."
		: string.IsNullOrWhiteSpace(User) ? "Refresh the workspace list to load your configured Perforce user." : null;
	bool SelectedWorkspaceMatches => SelectedWorkspace == null
		|| (string.Equals(Client, SelectedWorkspace.Name, _workspaceNameComparison)
			&& WorkspaceValidation.SamePath(Root, SelectedWorkspace.Root)
			&& (SelectedWorkspace.Port == null || SelectedWorkspace.Port == Port)
			&& (SelectedWorkspace.User == null || SelectedWorkspace.User == User));

	public string? ValidationMessage => WorkspaceValidation.Validate(Client, Root)
		?? ConnectionValidationMessage
		?? (!SelectedWorkspaceMatches ? "The selected workspace must keep its existing name and root and use its server and user. Select another workspace or choose Path to enter a new one." : WorkspaceCheck?.Message);

	partial void OnClientChanged(string? value) => ClearValidation();

	partial void OnRootChanged(string? value) => ClearValidation();

	partial void OnPortChanged(string? value) => InvalidateWorkspaces();

	partial void OnTargetStreamChanged(string? value)
	{
		ClearValidation();
		OnPropertyChanged(nameof(TargetWorkspaceStream));
	}

	partial void OnUserChanged(string? value) => InvalidateWorkspaces();

	partial void OnSelectedConnectionChanged(PerforceConnectionEntry? value)
	{
		if (value == null)
		{
			return;
		}
		_applyingWorkspace = true;
		try
		{
			SelectedWorkspace = null;
			Port = value.ServerAndPort;
			User = value.UserName;
		}
		finally
		{
			_applyingWorkspace = false;
		}
		ClearValidation();
		OnPropertyChanged(nameof(IsValid));
		_workspacesRequested = true;
		if (IsLoadingWorkspaces)
		{
			_reloadWorkspaces = true;
			_preserveReloadConnection = false;
		}
		else
		{
			_ = LoadWorkspacesAsync();
		}
	}

	void InvalidateWorkspaces()
	{
		if (_applyingWorkspace)
		{
			return;
		}
		_workspacesRequested = false;
		_reloadWorkspaces = false;
		_preserveReloadConnection = false;
		SelectedConnection = null;
		SelectedWorkspace = null;
		OnPropertyChanged(nameof(IsValid));
		ClearValidation();
	}

	internal void ApplyWorkspaceCheck(P4WorkspaceValidation? value)
	{
		WorkspaceCheck = value;
		OnPropertyChanged(nameof(ValidationMessage));
	}

	internal void SetFormCancellation(CancellationToken ct) => _formCancellation = ct;

	void ClearValidation()
	{
		WorkspaceCheck = null;
		OnPropertyChanged(nameof(ValidationMessage));
	}

	internal void ApplyDraft(OnboardInputDraft draft)
	{
		_workspaceDraftRevision++;
		string? previousPort = Port;
		string? previousUser = User;
		_workspaceNameComparison = draft.WorkspaceReview?.Check.StreamComparison ?? draft.WorkspaceNameComparison;
		SelectedWorkspace = draft.SelectedWorkspace;
		_applyingWorkspace = true;
		try
		{
			if (draft.Values.TryGetValue(OnboardInputNames.Port, out string? port))
			{
				Port = port;
			}
			if (draft.Values.TryGetValue(OnboardInputNames.User, out string? user))
			{
				User = user;
			}
			if (draft.Values.TryGetValue(OnboardInputNames.Client, out string? client))
			{
				Client = client;
			}
			if (draft.Values.TryGetValue(OnboardInputNames.Root, out string? root))
			{
				Root = root;
			}
		}
		finally
		{
			_applyingWorkspace = false;
		}
		if (Port != previousPort || User != previousUser)
		{
			_workspacesRequested = false;
			_reloadWorkspaces = false;
			_preserveReloadConnection = false;
			SelectedConnection = null;
		}
		if (draft.Values.TryGetValue(OnboardInputNames.ToolId, out string? toolId))
		{
			ToolId = toolId ?? "";
		}
		if (draft.Values.TryGetValue(OnboardInputNames.ToolPin, out string? pin))
		{
			PinnedDeploymentId = pin;
		}
		bool loadWorkspaces = draft.SelectedWorkspace != null && !_workspacesRequested;
		if (loadWorkspaces)
		{
			_workspacesRequested = true;
		}
		if (draft.SelectedWorkspace != null)
		{
			WorkspaceTabIndex = 1;
		}
		ApplyWorkspaceCheck(draft.WorkspaceReview?.Check);
		if (loadWorkspaces)
		{
			if (IsLoadingWorkspaces)
			{
				_reloadWorkspaces = true;
				_preserveReloadConnection = true;
			}
			else
			{
				_ = LoadWorkspacesAsync(preserveConnection: true);
			}
		}
	}

	/// <inheritdoc/>
	public bool TryRestoreInputs(IReadOnlyFlightPlanContext context)
	{
		string? toolId = context.Get<string>(DeployLeg.ToolIdKey);
		if (toolId != null)
		{
			ToolId = toolId;
			PinnedDeploymentId = context.Get<string>(DeployLeg.ToolPinKey);
		}
		Port = context.Get<string>(PortKey);
		User = context.Get<string>(UserKey);
		Client = context.Get<string>(ClientKey);
		Root = context.Get<string>(RootKey);
		return true;
	}

	/// <summary>Records confirmed workspace inputs and tool defaults for subsequent retries.</summary>
	public void SeedContext(IFlightPlanContext context)
	{
		context.Set(DeployLeg.ToolIdKey, ToolId);
		context.Set(DeployLeg.ToolPinKey, PinnedDeploymentId);
		context.Set(PortKey, Port);
		context.Set(UserKey, User);
		context.Set(ClientKey, Client);
		context.Set(RootKey, Root);
	}

	// Enumerate Perforce workspaces lazily — only when the Workspace picker is first shown, not on every open.
	partial void OnWorkspaceTabIndexChanged(int value)
	{
		if (value == 0)
		{
			SelectedWorkspace = null;
		}
		if (value == 1 && !_workspacesRequested && !IsLoadingWorkspaces)
		{
			_workspacesRequested = true;
			_ = LoadWorkspacesAsync();
		}
	}

	/// <summary>
	/// Re-queries this machine's workspaces on demand, so a workspace created or changed elsewhere while the form is
	/// open shows up without reopening it. Uses the selected connection account, or reloads the configured account for a manually entered server.
	/// </summary>
	[RelayCommand(CanExecute = nameof(CanRefreshWorkspaces))]
	void RefreshWorkspaces()
	{
		// Re-checked here because ICommand.Execute runs regardless of CanExecute: the attribute disables the button,
		// this keeps a programmatic call from starting a second concurrent query.
		if (CanRefreshWorkspaces)
		{
			_ = LoadWorkspacesAsync(refreshUser: SelectedConnection == null);
		}
	}

	// Picking a workspace restores its connection as well as its client name and root.
	partial void OnSelectedWorkspaceChanged(P4Workspace? value)
	{
		if (_refreshingWorkspaceList)
		{
			return;
		}
		if (value != null)
		{
			_applyingWorkspace = true;
			try
			{
				if (SelectedConnection != null && (SelectedConnection.ServerAndPort != value.Port || SelectedConnection.UserName != value.User))
				{
					SelectedConnection = null;
				}
				Port = value.Port ?? Port;
				User = value.User ?? User;
				Root = value.Root;
				Client = value.Name;
			}
			finally
			{
				_applyingWorkspace = false;
			}
		}
		ClearValidation();
		OnPropertyChanged(nameof(IsValid));
	}

	async Task LoadWorkspacesAsync(bool refreshUser = false, bool preserveConnection = false)
	{
		CancellationToken ct = _formCancellation;
		if (ct.IsCancellationRequested)
		{
			return;
		}
		int draftRevision = _workspaceDraftRevision;
		string? port = Port;
		string? user = User;
		string? client = Client;
		string? root = Root;
		P4Workspace? initialSelection = SelectedWorkspace;
		bool selectionMatchedInputs = SelectedWorkspaceMatches;
		long started = Environment.TickCount64;
		_workspacesRequested = true;
		IsLoadingWorkspaces = true;
		try
		{
			P4WorkspaceList result = await _workspaceProvider.GetWorkspacesAsync(port, refreshUser ? null : user, ct);
			IReadOnlyList<P4Workspace> workspaces = result.Workspaces;
			if (ct.IsCancellationRequested || draftRevision != _workspaceDraftRevision || Port != port || User != user)
			{
				return;
			}
			WorkspaceRefreshMessage = null;
			WorkspaceSource = result.Port == null ? null : $"Workspaces from {result.Port}";
			_workspaceNameComparison = result.NameComparison;
			P4Workspace? selected = SelectedWorkspace;
			bool applyWorkspaceValues = selectionMatchedInputs && selected == initialSelection && Client == client && Root == root;
			_applyingWorkspace = true;
			try
			{
				if (!preserveConnection)
				{
					Port = result.Port ?? Port;
					User = result.User ?? User;
				}
			}
			finally
			{
				_applyingWorkspace = false;
			}
			if (Port != port || User != user)
			{
				SelectedConnection = null;
				ClearValidation();
			}
			_refreshingWorkspaceList = true;
			try
			{
				Workspaces.Clear();
				foreach (P4Workspace workspace in workspaces)
				{
					Workspaces.Add(workspace);
				}
				SelectedWorkspace = workspaces.FirstOrDefault(workspace => selected != null && string.Equals(workspace.Name, selected.Name, result.NameComparison)
					&& workspace.Port == selected.Port && workspace.User == selected.User) ?? (applyWorkspaceValues ? null : selected);
			}
			finally
			{
				_refreshingWorkspaceList = false;
			}
			if (SelectedWorkspace != null && applyWorkspaceValues)
			{
				P4WorkspaceValidation? currentReview = WorkspaceCheck;
				OnSelectedWorkspaceChanged(SelectedWorkspace);
				if (SelectedWorkspace == initialSelection && Port == port && User == user && Client == client && Root == root)
				{
					ApplyWorkspaceCheck(currentReview);
				}
			}
			OnPropertyChanged(nameof(HasWorkspaces));
			OnPropertyChanged(nameof(IsValid));
			OnPropertyChanged(nameof(ValidationMessage));
	
			OnPropertyChanged(nameof(ShowWorkspaceSkeleton));
			OnPropertyChanged(nameof(ShowNoWorkspaces));

			long remaining = WorkspaceLoadingFloorMs - (Environment.TickCount64 - started);
			if (remaining > 0)
			{
				await Task.Delay((int)remaining, ct);
			}
		}
		catch (OperationCanceledException) when (ct.IsCancellationRequested)
		{
		}
		catch (Exception ex)
		{
			_logger.LogInformation(ex, "Unable to refresh the workspace picker.");
			if (!ct.IsCancellationRequested && draftRevision == _workspaceDraftRevision && Port == port && User == user)
			{
				WorkspaceRefreshMessage = "Couldn't refresh workspaces. Check the server and Perforce sign-in, then try again.";
			}
		}
		finally
		{
			IsLoadingWorkspaces = false;
			if (_formCancellation.IsCancellationRequested)
			{
				_reloadWorkspaces = false;
				_preserveReloadConnection = false;
				_workspacesRequested = false;
			}
			if (draftRevision != _workspaceDraftRevision && _workspacesRequested)
			{
				_reloadWorkspaces = true;
				_preserveReloadConnection = true;
			}
			if (_reloadWorkspaces)
			{
				_reloadWorkspaces = false;
				bool preserveConnectionOnReload = _preserveReloadConnection;
				_preserveReloadConnection = false;
				_ = LoadWorkspacesAsync(preserveConnection: preserveConnectionOnReload);
			}
		}
	}
}
