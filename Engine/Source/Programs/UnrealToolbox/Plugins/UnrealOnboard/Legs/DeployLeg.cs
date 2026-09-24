// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.ObjectModel;
using System.Text.Json;
using System.Text.Json.Nodes;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The deploy leg type — one class carrying both halves of the leg (D-LC-9): the flight-plan form section the user
/// edits (the Perforce connection <see cref="Port"/>/<see cref="User"/>/<see cref="Client"/> and the workspace
/// <see cref="Root"/>, chosen by path or by picking one of this machine's Perforce workspaces, which fills both
/// <see cref="Root"/> and <see cref="Client"/>), and the <see cref="ILeg"/> executor that runs deploy.exe. One
/// instance per flight-plan session, so a session's edits never leak into the next.
/// <para>
/// The form fields are seeded at construction: the tool identity (<see cref="ToolId"/>/
/// <see cref="PinnedDeploymentId"/>) from the plugin's persisted, editable setting (D-STM-2), the Perforce connection
/// from the ambient Perforce environment. The read-only username uses the shared Perforce settings so it matches
/// the account the connection uses, including Perforce's default when P4USER is unset. New boarding-pass forms
/// suggest a stream-specific client and folder until the user edits them. Saved connections retain their paired account.
/// </para>
/// <para>
/// The two halves meet at the flight plan's context: <see cref="SeedContext"/> writes the confirmed connection at
/// confirm, and <see cref="ExecuteAsync"/> reads it back from there — so a run uses what the user confirmed, not
/// whatever the (still live, still editable) form holds when the journey reaches this leg.
/// </para>
/// </summary>
[LegType("deploy")]
sealed partial class DeployLeg : ObservableObject, ILeg
{
	/// <summary>How long the workspace-loading skeleton is held, so a fast query doesn't flicker it on and off.</summary>
	const int WorkspaceLoadingFloorMs = 400;

	/// <summary>The context key carrying the confirmed Perforce server address (<c>P4PORT</c>).</summary>
	internal const string PortKey = "deploy.p4.port";

	/// <summary>The context key carrying the confirmed Perforce user (<c>P4USER</c>).</summary>
	internal const string UserKey = "deploy.p4.user";

	/// <summary>The context key carrying the confirmed Perforce client/workspace name (<c>P4CLIENT</c>).</summary>
	internal const string ClientKey = "deploy.p4.client";

	/// <summary>The context key carrying the confirmed workspace root directory.</summary>
	internal const string RootKey = "deploy.p4.root";

	/// <summary>The tool's entry binary — this leg's knowledge, not the generic Horde tool service's (D-LC-4).</summary>
	const string DeployExecutable = "deploy.exe";

	readonly IP4WorkspaceProvider _workspaceProvider;
	readonly IHordeToolService _toolService;
	readonly IProcessRunner _processRunner;
	readonly ILogger<DeployLeg> _logger;
	bool _workspacesRequested;
	bool _refreshingWorkspaceList;
	bool _applyingWorkspace;
	bool _reloadWorkspaces;
	bool _applyingSuggestion;
	bool _clientEdited;
	bool _rootEdited;
	string? _suggestedStream;
	string? _suggestionSuffix;
	IReadOnlyList<DiskUsageRowViewModel> _suggestionDrives = Array.Empty<DiskUsageRowViewModel>();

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

	public DeployLeg(
		IP4WorkspaceProvider workspaceProvider,
		JsonConfig<UnrealOnboardSettings> store,
		IPerforceEnvironment environment,
		IHordeToolService toolService,
		IProcessRunner processRunner,
		ILogger<DeployLeg> logger,
		JsonConfig<PerforceConnectionSettings>? connections = null)
	{
		_workspaceProvider = workspaceProvider;
		_toolService = toolService;
		_processRunner = processRunner;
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

#pragma warning disable CA1822 // Avalonia and registration consumers read this label from the DeployLeg instance.
	/// <summary>Short label for this leg's form section.</summary>
	public string Title => "Deploy";
#pragma warning restore CA1822

	internal void LogFolderPickerFailure(Exception ex)
		=> _logger.LogWarning(ex, "Unable to open the workspace root folder picker.");

	/// <summary>Whether the section holds enough to run — gates the flight plan's Confirm.</summary>
	public bool IsValid => WorkspaceValidation.Validate(Client, Root) == null && ConnectionValidationMessage == null && SelectedWorkspaceMatches;

	public bool IsInputProperty(string? propertyName) => string.IsNullOrEmpty(propertyName)
		|| propertyName is nameof(Port) or nameof(User) or nameof(Client) or nameof(Root) or nameof(SelectedWorkspace) or nameof(TargetStream) or nameof(ToolId) or nameof(PinnedDeploymentId);

	string? ConnectionValidationMessage => string.IsNullOrWhiteSpace(Port)
		? "Enter a Perforce server or select a workspace."
		: string.IsNullOrWhiteSpace(User) ? "Refresh the workspace list to load your configured Perforce user." : null;
	bool SelectedWorkspaceMatches => SelectedWorkspace == null
		|| (string.Equals(Client, SelectedWorkspace.Name, StringComparison.Ordinal)
			&& WorkspaceValidation.SamePath(Root, SelectedWorkspace.Root));

	public string? ValidationMessage => WorkspaceValidation.Validate(Client, Root)
		?? ConnectionValidationMessage
		?? (!SelectedWorkspaceMatches ? "The selected workspace must keep its existing name and root. Select another workspace or choose Path to enter a new one." : WorkspaceCheck?.Message);

	partial void OnClientChanged(string? value)
	{
		_clientEdited |= !_applyingSuggestion;
		ClearValidation();
	}

	partial void OnRootChanged(string? value)
	{
		_rootEdited |= !_applyingSuggestion;
		ClearValidation();
	}

	partial void OnPortChanged(string? value) => InvalidateWorkspaces();

	partial void OnTargetStreamChanged(string? value)
	{
		ClearValidation();
		OnPropertyChanged(nameof(TargetWorkspaceStream));
	}

	partial void OnUserChanged(string? value)
	{
		InvalidateWorkspaces();
		UpdateSuggestedClient();
	}

	internal void SuggestWorkspace(BoardingPass pass, IReadOnlyList<DiskUsageRowViewModel> drives)
	{
		if (_suggestionSuffix != null)
		{
			return;
		}
		_suggestedStream = WorkspaceNamePart(string.IsNullOrWhiteSpace(pass.Stream) ? pass.Identifier : pass.Stream);
		_suggestionSuffix = Guid.NewGuid().ToString("N")[..8];
		_suggestionDrives = drives;
		UpdateSuggestedClient();
		if (!_rootEdited && drives.Count > 0 && !string.IsNullOrWhiteSpace(Port) && !_workspacesRequested && !IsLoadingWorkspaces)
		{
			_ = LoadWorkspacesAsync();
		}
		if (!IsLoadingWorkspaces)
		{
			UpdateSuggestedRoot();
		}
	}

	void UpdateSuggestedRoot()
	{
		if (_rootEdited || _suggestionSuffix == null)
		{
			return;
		}
		DiskUsageRowViewModel? drive = _suggestionDrives
			.OrderByDescending(candidate => Workspaces.Any(workspace => Path.IsPathFullyQualified(workspace.Root)
				&& WorkspaceValidation.SamePath(candidate.Drive, Path.GetPathRoot(workspace.Root))))
			.ThenBy(candidate => WorkspaceValidation.SamePath(candidate.Drive, Path.GetPathRoot(Environment.SystemDirectory)))
			.ThenByDescending(candidate => candidate.FreeBytes)
			.ThenBy(candidate => candidate.Drive, StringComparer.OrdinalIgnoreCase).FirstOrDefault();
		if (drive != null)
		{
			_applyingSuggestion = true;
			try
			{
				Root = Path.Combine(drive.Drive, "Workspaces", $"{_suggestedStream}_{_suggestionSuffix}");
			}
			finally
			{
				_applyingSuggestion = false;
			}
		}
	}

	void UpdateSuggestedClient()
	{
		if (_clientEdited || _suggestionSuffix == null)
		{
			return;
		}
		_applyingSuggestion = true;
		try
		{
			Client = $"{WorkspaceNamePart(User ?? Environment.UserName)}_{WorkspaceNamePart(Environment.MachineName)}_{_suggestedStream}_{_suggestionSuffix}";
		}
		finally
		{
			_applyingSuggestion = false;
		}
	}

	static string WorkspaceNamePart(string value)
	{
		string part = new string(value.Select(character => char.IsAsciiLetterOrDigit(character) || character is '_' or '-' or '.' ? character : '-').ToArray()).Replace("..", "-", StringComparison.Ordinal).Trim('-', '_', '.');
		return part.Length == 0 ? "Workspace" : part;
	}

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
		SelectedConnection = null;
		SelectedWorkspace = null;
		OnPropertyChanged(nameof(IsValid));
		ClearValidation();
	}

	void ClearValidation()
	{
		WorkspaceCheck = null;
		OnPropertyChanged(nameof(ValidationMessage));
	}

	public async Task<bool> ValidateAsync(CancellationToken ct)
	{
		if (!IsValid)
		{
			return false;
		}
		string? port = Port;
		string? user = User;
		string client = Client!;
		string root = Root!;
		string? targetStream = TargetStream;
		P4WorkspaceValidation result;
		try
		{
			bool isFile = await Task.Run(() => File.Exists(Path.TrimEndingDirectorySeparator(Path.GetFullPath(root))), ct).WaitAsync(ct);
			result = isFile ? new P4WorkspaceValidation("Choose a folder, not an existing file.")
				: await _workspaceProvider.ValidateWorkspaceAsync(port, user, client, root, targetStream, ct);
		}
		catch (OperationCanceledException)
		{
			throw;
		}
		catch (Exception ex)
		{
			_logger.LogInformation(ex, "Unable to validate the Onboard workspace.");
			result = new P4WorkspaceValidation("Could not verify the workspace. Check the Perforce server, user and sign-in, then check again.");
		}
		ct.ThrowIfCancellationRequested();
		if (Port != port || User != user || Client != client || Root != root || TargetStream != targetStream)
		{
			return false;
		}
		WorkspaceCheck = result;
		OnPropertyChanged(nameof(ValidationMessage));
		return result.IsValid;
	}

	/// <inheritdoc/>
	public bool TryRestoreInputs(IFlightPlanContext context)
	{
		string? toolId = context.Get<string>("deploy.tool.id");
		if (toolId != null)
		{
			ToolId = toolId;
			PinnedDeploymentId = context.Get<string>("deploy.tool.pin");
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
		context.Set("deploy.tool.id", ToolId);
		context.Set("deploy.tool.pin", PinnedDeploymentId);
		context.Set(PortKey, Port);
		context.Set(UserKey, User);
		context.Set(ClientKey, Client);
		context.Set(RootKey, Root);
	}

	/// <inheritdoc/>
	public async Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
	{
		BoardingPassParameters parameters = package is BoardingPass pass ? pass.Parameters : BoardingPassParameters.Empty;
		FileReference ticket = JourneyPaths.Ticket(journeyDir);
		List<string> arguments = new List<string>(BuildArguments(context, ticket));
		arguments.AddRange(parameters.BuildArguments(context));
		IReadOnlyList<string> secrets = parameters.GetSecrets(context);
		(string toolId, string? pinnedDeploymentId) = ResolveToolIdentity(config);
		ResolvedTool tool = await _toolService.ResolveAsync(toolId, pinnedDeploymentId, ct);
		FileReference deployExe = FileReference.Combine(tool.Directory, DeployExecutable);

		// Parameter values travel as arguments. Preserve the original ticket bytes.
		await FileReference.WriteAllTextAsync(ticket, package.RawJson, ct);

		void WriteOutput(OutputLine line) => output.Write(line with { Text = Redact(line.Text, secrets) });
		try
		{
			await using IAwaitableProcessHandle handle = _processRunner.Start(new ContainedLaunch(deployExe.FullName, arguments)
			{
				Output = new SplitOutputBlock(WriteOutput, WriteOutput),
			});
			int exitCode = await handle.WaitForExitAsync(ct);
			return exitCode == 0 ? LegResult.Completed : LegResult.Failed;
		}
		catch (OperationCanceledException)
		{
			return LegResult.Cancelled;
		}
		catch (Exception ex) when (secrets.Count > 0)
		{
			// Process failures may include arguments. Do not retain an unredacted inner exception.
			throw new InvalidOperationException(Redact(ex.Message, secrets));
		}
	}

	static string Redact(string text, IReadOnlyList<string> secrets)
	{
		foreach (string secret in secrets)
		{
			text = text.Replace(secret, "[redacted]", StringComparison.Ordinal);
		}
		return text;
	}

	// deploy.exe command line (deploy.py's --key=value form). The ticket is the journey's copied boarding pass; the
	// connection comes from the context SeedContext filled at confirm, an unset value contributing no flag at all.
	static IReadOnlyList<string> BuildArguments(IFlightPlanContext context, FileReference ticket)
	{
		List<string> args = new List<string> { $"--ticket={ticket.FullName}" };
		Add(args, "root", context.Get<string>(RootKey));
		Add(args, "port", context.Get<string>(PortKey));
		Add(args, "user", context.Get<string>(UserKey));
		Add(args, "client", context.Get<string>(ClientKey));
		return args;

		static void Add(List<string> args, string name, string? value)
		{
			if (!string.IsNullOrWhiteSpace(value))
			{
				args.Add($"--{name}={value}");
			}
		}
	}

	/// <summary>
	/// The tool identity a run uses: the declaring entry's own config first, falling back to the persisted setting
	/// <see cref="ToolId"/>/<see cref="PinnedDeploymentId"/> carry (D-STM-2 as amended by D-LC-9), so a package can name
	/// the tool it needs without a separate requirement type. The two keys fall back independently — a config naming
	/// only one keeps the setting's value for the other.
	/// <para>
	/// The declared shape is <c>{ "toolId": "deploy-tool-windows", "pinnedDeploymentId": "&lt;deployment&gt;" }</c>,
	/// read with the plugin's shared <see cref="UnrealOnboardJson.Options"/> so it follows the same camelCase,
	/// case-insensitive convention as the rest of the plugin's JSON. A key that is absent, null, or blank is unset and
	/// takes the setting's value, as does a key the shape does not recognise — a package with no opinion about the tool
	/// declares nothing, which is the ordinary path, not an error. What is logged and declares nothing is a config that
	/// is not a JSON object, or that gives a recognised key a wrong-typed value.
	/// </para>
	/// </summary>
	internal (string ToolId, string? PinnedDeploymentId) ResolveToolIdentity(JsonNode? config)
	{
		DeclaredToolIdentity? declared;
		try
		{
			declared = config.Deserialize<DeclaredToolIdentity>(UnrealOnboardJson.Options);
		}
		catch (JsonException ex)
		{
			// Hand-authored package data: a config the reader rejects — not an object, or a recognised key with a
			// wrong-typed value — degrades to the configured tool rather than failing the run, and is logged so the
			// authoring mistake stays visible.
			_logger.LogWarning(ex, "The deploy leg's declared config is not a tool identity; using the configured deploy tool.");
			declared = null;
		}

		return (
			string.IsNullOrWhiteSpace(declared?.ToolId) ? ToolId : declared.ToolId,
			string.IsNullOrWhiteSpace(declared?.PinnedDeploymentId) ? PinnedDeploymentId : declared.PinnedDeploymentId);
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

	async Task LoadWorkspacesAsync(bool refreshUser = false)
	{
		string? port = Port;
		string? user = User;
		long started = Environment.TickCount64;
		_workspacesRequested = true;
		IsLoadingWorkspaces = true;
		try
		{
			P4WorkspaceList result = await _workspaceProvider.GetWorkspacesAsync(port, refreshUser ? null : user, CancellationToken.None);
			IReadOnlyList<P4Workspace> workspaces = result.Workspaces;
			if (Port != port || User != user)
			{
				return;
			}
			WorkspaceRefreshMessage = null;
			WorkspaceSource = result.Port == null ? null : $"Workspaces from {result.Port}";
			P4Workspace? selected = SelectedWorkspace;
			_applyingWorkspace = true;
			try
			{
				Port = result.Port ?? Port;
				User = result.User ?? User;
			}
			finally
			{
				_applyingWorkspace = false;
			}
			_refreshingWorkspaceList = true;
			try
			{
				Workspaces.Clear();
				foreach (P4Workspace workspace in workspaces)
				{
					Workspaces.Add(workspace);
				}
				SelectedWorkspace = workspaces.FirstOrDefault(workspace => selected != null && workspace.Name == selected.Name
					&& workspace.Port == selected.Port && workspace.User == selected.User);
			}
			finally
			{
				_refreshingWorkspaceList = false;
			}
			if (SelectedWorkspace != null)
			{
				OnSelectedWorkspaceChanged(SelectedWorkspace);
			}
			OnPropertyChanged(nameof(HasWorkspaces));
	
			OnPropertyChanged(nameof(ShowWorkspaceSkeleton));
			OnPropertyChanged(nameof(ShowNoWorkspaces));

			long remaining = WorkspaceLoadingFloorMs - (Environment.TickCount64 - started);
			if (remaining > 0)
			{
				await Task.Delay((int)remaining);
			}
		}
		catch (Exception ex)
		{
			_logger.LogInformation(ex, "Unable to refresh the workspace picker.");
			if (Port == port && User == user)
			{
				WorkspaceRefreshMessage = "Couldn't refresh workspaces. Check the server and Perforce sign-in, then try again.";
			}
		}
		finally
		{
			if (!_reloadWorkspaces)
			{
				UpdateSuggestedRoot();
			}
			IsLoadingWorkspaces = false;
			if (_reloadWorkspaces)
			{
				_reloadWorkspaces = false;
				_ = LoadWorkspacesAsync();
			}
		}
	}

	/// <summary>The tool identity a package's declared leg config may carry — this leg type's own payload shape, which
	/// no generic code reads (D-LC-9). Both keys are optional; an omitted one keeps the persisted setting's value.</summary>
	sealed record DeclaredToolIdentity(string? ToolId, string? PinnedDeploymentId);
}
