// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Specialized;
using System.Diagnostics;
using System.Text;
using System.Text.Json;
using System.Web;
using EpicGames.Core;
using EpicGames.Perforce;
using HordeCommon.Rpc.Messages;
using JobDriver.Utility;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;

namespace JobDriver.Execution;

/// <summary>
/// Options for <see cref="PerforceMaterializer" />
/// </summary>
/// <param name="DirPath">Base directory for this workspace</param>
/// <param name="AgentWorkspace">Workspace options</param>
/// <param name="HostName">Optional hostname override</param>
/// <param name="EnvVars">Optional environment variables to specify</param>
/// <param name="SyncThreads">Number of threads to use when syncing a Perforce workspace</param>
/// <param name="SyncBatch">How many files in each sync batch</param>
/// <param name="SyncBatchSize">Size of each sync batch</param>
/// <param name="MaxFileConcurrency">Maximum number of concurrent file system operations (copying, moving, deleting)</param>
/// <param name="MaxFileScanConcurrency">Maximum number of current file system scaning operations (file system discovery, traversing)</param>
/// <param name="UseModTime">Whether to use ModTime flag on the workspace</param>
public record PerforceMaterializerOptions(
	string DirPath,
	RpcAgentWorkspace AgentWorkspace,
	string? HostName,
	IReadOnlyDictionary<string, string>? EnvVars,
	int SyncThreads,
	int SyncBatch,
	int SyncBatchSize,
	int MaxFileConcurrency,
	int MaxFileScanConcurrency,
	bool UseModTime = false)
{
	/// <inheritdoc cref="PerforceMaterializerOptions(String, RpcAgentWorkspace, String, IReadOnlyDictionary{String, String}, Int32, Int32, Int32, Int32, Int32, Boolean)"/>
	public PerforceMaterializerOptions(string dirPath, RpcAgentWorkspace agentWorkspace, string? hostName = null, IReadOnlyDictionary<string, string>? envVars = null, int syncThreads = -1, int syncBatch = -1, int syncBatchSize = -1, int? maxFileConcurrency = null, int? maxFileScanConcurrency = null, bool bUseModTime = false)
		: this(
			  dirPath,
			  agentWorkspace,
		      hostName,
			  envVars,
			  syncThreads,
			  syncBatch,
			  syncBatchSize,
			  maxFileConcurrency ?? GetDefaultThreadCount(4),
			  maxFileScanConcurrency ?? GetDefaultThreadCount(4),
			  bUseModTime)
	{ }

	static int GetDefaultThreadCount(int defaultValue)
			=> Math.Min(defaultValue, Math.Max(Environment.ProcessorCount - 1, 1));

	/// <summary>
	/// Parse options from <see cref="RpcAgentWorkspace.Method" /> as HTTP query string
	/// </summary>
	/// <param name="dirPath">Base directory for this workspace</param>
	/// <param name="agentWorkspace">Workspace options</param>
	public static PerforceMaterializerOptions FromMethodString(string dirPath, RpcAgentWorkspace agentWorkspace)
	{
		const string NameKey = "name";
		const string PerforceMaterializerValue = "perforce";
		const string SyncThreadsKey = "syncThreads";
		const string SyncBatchKey = "syncBatch";
		const string SyncBatchSizeKey = "syncBatchSize";
		const string MaxFileConcurrencyKey = "maxFileConcurrency";
		const string MaxFileScanConcurrencyKey = "maxFileScanConcurrency";
		const string UseModTimeKey = "useModTime";
		
		PerforceMaterializerOptions options = new (dirPath, agentWorkspace);
		if (!String.IsNullOrEmpty(agentWorkspace.Method))
		{
			NameValueCollection nameValues = HttpUtility.ParseQueryString(agentWorkspace.Method);
			if (String.Equals(nameValues[NameKey], PerforceMaterializerValue, StringComparison.OrdinalIgnoreCase))
			{
				if (Int32.TryParse(nameValues[SyncThreadsKey], out int threads))
				{
					options = options with { SyncThreads = threads };
				}
				if (Int32.TryParse(nameValues[SyncBatchKey], out int batch))
				{
					options = options with { SyncBatch = batch };
				}
				if (Int32.TryParse(nameValues[SyncBatchSizeKey], out int batchSize))
				{
					options = options with { SyncBatchSize = batchSize };
				}
				if (String.Equals(nameValues[UseModTimeKey], "true", StringComparison.OrdinalIgnoreCase))
				{
					options = options with { UseModTime = true };
				}
				if (String.Equals(nameValues[UseModTimeKey], "false", StringComparison.OrdinalIgnoreCase))
				{
					options = options with { UseModTime = false };
				}
				if (Int32.TryParse(nameValues[MaxFileConcurrencyKey], out int maxConcurrency))
				{
					options = options with { MaxFileConcurrency = maxConcurrency };
				}
				if (Int32.TryParse(nameValues[MaxFileScanConcurrencyKey], out int maxScanConcurrency))
				{
					options = options with { MaxFileScanConcurrency = maxScanConcurrency };
				}
			}
		}

		return options;
	}
}

/// <summary>
/// Materializer using standard Perforce client for syncing files
/// Main use-case are for agents using only a single stream.
/// For example, incremental build agents, as stream switching has not been optimized.
/// </summary>
public sealed class PerforceMaterializer : IWorkspaceMaterializer
{
	/// <summary>
	/// Name of this materializer
	/// </summary>
	public const string TypeName = "Perforce";

	internal const int CurrentStateVersion = 2;
	internal enum TransactionStatus { Clean = 0, Dirty = 1 }

	internal record WorkspaceFile(string ClientFile, string LocalFile);
	// Changelist is a long: Perforce changelist numbers can exceed int.MaxValue (~2.1B) in large depots.
	internal record ImportWithCL(string ClientPath, long Changelist);
	// NOTE: ImportsWithCLs / StreamViewHash / StreamView / StreamChangeView were added as *optional* trailing fields
	// WITHOUT bumping CurrentStateVersion. This is deliberate so that an upgrade from older state does
	// not trip the version check and force a full workspace wipe. Consequences to be aware of:
	//  - Upgrade (old JSON -> new binary): the new fields deserialize to null; the "null StreamViewHash
	//    => treat view as changed" guard below keeps that conservative.
	//  - Rollback (new JSON -> older binary): the extra properties are silently ignored and dropped on
	//    the next save; the Version field still reads 2, so there is no rollback signal. Forward-only
	//    rollout is assumed. If that assumption ever changes, bump the version and treat v2 as
	//    "view-unknown" (reconcile) rather than dirty.
	internal record State(
		int Version,
		TransactionStatus Status,
		string Client,
		string Identifier,
		string Stream,
		int Changelist,
		int ShelvedChangelist,
		List<WorkspaceFile> DirtyFiles,
		List<ImportWithCL>? ImportsWithCLs = null,
		string? StreamViewHash = null,
		List<string>? StreamView = null,
		List<string>? StreamChangeView = null);
	
	/// <inheritdoc/>
	public DirectoryReference SyncDir { get; }

	/// <inheritdoc/>
	public DirectoryReference BaseDir { get; }

	/// <inheritdoc/>
	public string Name => TypeName;

	/// <inheritdoc/>
	public string Identifier { get; }

	/// <inheritdoc/>
	public IReadOnlyDictionary<string, string> EnvironmentVariables { get; private set; }
	
	/// <inheritdoc/>
	public bool IsPerforceWorkspace { get; } = true;
	
	private static readonly JsonSerializerOptions s_jsonOptions = new() { WriteIndented = true };
	private readonly PerforceMaterializerOptions _options;
	private readonly Tracer _tracer;
	private readonly ILogger _logger;
	private readonly DirectoryReference _metadataDir;
	private readonly DirectoryReference _workspaceDir;
	private PerforceSettings? _perforceSettings;
	private IPerforceConnection? _perforceWithoutClient;
	private IPerforceConnection? _perforceWithClient;
	private List<string>? _streamView;
	private List<string>? _streamChangeView;
	private int? _lastSyncedChangeNum;
	private SyncOptions? _lastSyncOptions;
    private bool _isFreshSync;
	private const string StateFilename = "State.json";
	private const bool PreferNativePerforceClient = true;
	private const int MaxFilesLogged = 500;
	private readonly string _stateFile;
	private readonly string _stateTempFile;
	private PerforceMetadataLogger? _perforceLogger;

	/// <summary>
	/// Constructor
	/// </summary>
	public PerforceMaterializer(PerforceMaterializerOptions options, Tracer tracer, ILogger logger)
	{
		_options = options.SyncThreads == -1 ? options with { SyncThreads = GetDefaultThreadCount(6) } : options;
		Identifier = options.AgentWorkspace.Identifier;
		EnvironmentVariables = options.EnvVars ?? new Dictionary<string, string>();
		_tracer = tracer;
		_logger = logger;
		_metadataDir = DirectoryReference.Combine(new DirectoryReference(_options.DirPath), Identifier);
		_workspaceDir = DirectoryReference.Combine(_metadataDir, "Sync");
		_stateFile = Path.Join(_metadataDir.FullName, StateFilename);
		_stateTempFile = Path.Join(_metadataDir.FullName, StateFilename + ".tmp");
		SyncDir = _workspaceDir;
		BaseDir = _metadataDir;
	}
	
	/// <inheritdoc/>
	public void Dispose()
	{
		_perforceWithClient?.Dispose();
		_perforceWithoutClient?.Dispose();
	}
	
	private async Task InitializeAsync(CancellationToken cancellationToken)
	{
		if (_perforceSettings != null)
		{
			return;
		}
		
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(PerforceMaterializer)}.{nameof(InitializeAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope("Initializing...");
		Stopwatch timer = Stopwatch.StartNew();
		
		const bool PreferNative = true;
		RpcAgentWorkspace raw = _options.AgentWorkspace;
		PerforceSettings tempSettings = new(raw.ServerAndPort, raw.UserName) { PreferNativeClient = PreferNative, Password = raw.Ticket };
		_perforceWithoutClient = await PerforceConnection.CreateAsync(tempSettings, _logger);
		if (String.IsNullOrEmpty(raw.Password))
		{
			_logger.LogInformation("Perforce password not set - skipping login");
		}
		else
		{
			await _perforceWithoutClient.LoginAsync(raw.Password, cancellationToken);
		}
		
		
		// Get the host name, and fill in any missing metadata about the connection
		InfoRecord info = await _perforceWithoutClient.GetInfoAsync(InfoOptions.ShortOutput, cancellationToken);
		
		string? hostName = info.ClientHost;
		if (hostName == null)
		{
			throw new Exception("Unable to determine Perforce host name");
		}
		
		// Replace invalid characters in the workspace identifier with a '+' character
		// Append the slot index, if it's non-zero
		//			my $slot_idx = $optional_arguments->{'slot_idx'} || 0;
		//			$workspace_identifier .= sprintf("+%02d", $slot_idx) if $slot_idx;
		// If running on an edge server, append the server ID to the client name
		string edgeSuffix = String.Empty;
		if (info is { Services: not null, ServerId: not null })
		{
			string[] services = info.Services.Split(' ', StringSplitOptions.RemoveEmptyEntries);
			if (services.Any(x => x.Equals("edge-server", StringComparison.OrdinalIgnoreCase)))
			{
				edgeSuffix = $"+{info.ServerId}";
			}
		}
		
		StreamRecord stream = await _perforceWithoutClient.GetStreamAsync(_options.AgentWorkspace.Stream, true, cancellationToken);
		_streamView = stream.View;
		// "p4 stream -o -v" does not put @CL pins in the generated View. All pins, including pins
		// inherited from parent stream specs, appear only in the computed ChangeView field, one
		// "//depot/path/...@<CL>" line per pin. Code that reads only the View cannot see pin moves.
		_streamChangeView = stream.ChangeView;
		
		string clientName = $"Horde+PM+{WorkspaceInfo.GetNormalizedHostName(hostName)}+{raw.Identifier}{edgeSuffix}";
		_perforceSettings = new PerforceSettings(_perforceWithoutClient.Settings) { ClientName = clientName, PreferNativeClient = PreferNative };
		status.Progress = $"({timer.Elapsed.TotalSeconds:0.0}s)";
	}

	/// <inheritdoc/>
	public ILogger GetLogger(ILogger logger)
	{
		_perforceLogger = new PerforceMetadataLogger(logger);
		AddClientViewToLogger();
		return _perforceLogger;
	}

	/// <inheritdoc/>
	public async Task SyncAsync(int changeNum, int shelveChangeNum, SyncOptions options, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(PerforceMaterializer)}.{nameof(SyncAsync)}");
		
		await InitializeAsync(cancellationToken);
		if (_perforceSettings == null || _perforceWithoutClient == null)
		{
			throw new WorkspaceMaterializationException("Perforce settings/client not initialized!");
		}

		_lastSyncOptions = options;
		State? state = await LoadStateAsync(cancellationToken);
		_isFreshSync = state == null;

		// Check if stream view or imports changed
		// Note: On upgrade from old state (no hash), conservatively assume view HAS changed to force a sync
		// ComputeStreamViewHash parses the view, which can throw on a malformed line. A parse failure must
		// NOT abort the sync (this runs on EVERY sync, not just edge switches) - fall back to "treat as
		// changed" + a normal final sync. currentViewParseFailed also disables the destructive removed-path
		// cleanup below: if we couldn't parse the current view, an empty parse result must never be read as
		// "every path was removed" (which would delete the whole workspace).
		string currentViewHash = string.Empty;
		bool currentViewParseFailed = false;
		try
		{
			currentViewHash = ComputeStreamViewHash();
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "Failed to parse current stream view for hashing; treating view as changed and relying on the final sync");
			currentViewParseFailed = true;
		}
		bool streamViewChanged = currentViewParseFailed || string.IsNullOrEmpty(state?.StreamViewHash) || state.StreamViewHash != currentViewHash;
		// True only when we had a prior hash that ACTUALLY differs - i.e. a change we detected - versus a
		// pure upgrade where streamViewChanged is true only because there is no baseline hash yet. Used to
		// avoid a fleet-wide re-sync on the first post-deploy edge switch (see the !havePreviousView branch).
		bool detectedRealViewChange = !currentViewParseFailed && !string.IsNullOrEmpty(state?.StreamViewHash) && state.StreamViewHash != currentViewHash;

		// A persisted shelve may already have been finalized. DirtyFiles tracks any applied overlay,
		// and RevertInternalAsync restores those files before the edge-switch flush below.
		bool isClientNameChange = state != null
			&& state.Version == CurrentStateVersion
			&& state.Status != TransactionStatus.Dirty
			&& state.Identifier == Identifier
			&& state.Stream == _options.AgentWorkspace.Stream
			&& state.Client != _perforceSettings!.ClientName
			&& state.Changelist != -1;

		// Derive the decision from the logged reasons so diagnostics and behavior stay consistent.
		List<string> dirtyReasons = [];
		if (state == null)
		{
			dirtyReasons.Add("missing state");
		}
		else
		{
			if (state.Version != CurrentStateVersion)
			{
				dirtyReasons.Add($"version mismatch ({state.Version} -> {CurrentStateVersion})");
			}
			if (state.Status == TransactionStatus.Dirty)
			{
				dirtyReasons.Add("previous transaction did not complete (dirty status)");
			}
			if (state.Identifier != Identifier)
			{
				dirtyReasons.Add($"identifier mismatch ({state.Identifier} -> {Identifier})");
			}
			if (state.Stream != _options.AgentWorkspace.Stream)
			{
				dirtyReasons.Add($"stream mismatch ({state.Stream} -> {_options.AgentWorkspace.Stream})");
			}
			if (!isClientNameChange && state.Client != _perforceSettings!.ClientName)
			{
				dirtyReasons.Add($"client mismatch that is not a plain edge server switch ({state.Client} -> {_perforceSettings.ClientName})");
			}
			if (state.Changelist == -1)
			{
				dirtyReasons.Add("no valid changelist in state");
			}
		}
		bool isDirty = dirtyReasons.Count > 0;

		_logger.LogInformation("Status: {Status}\nVersion: {PrevVersion} -> {Version}\nClient: {PrevClient} -> {Client}\nIdentifier: {PrevId} -> {Id}\nStream: {PrevStream} -> {Stream}\nCL: {PrevCl} -> {Cl}\nShelve: {PrevShelve} -> {Shelve}\nView Changed: {ViewChanged}\nClient Name Change: {ClientNameChange}\nDirty: {Dirty}",
			state?.Status,
			state?.Version,
			CurrentStateVersion,
			state?.Client, _perforceSettings.ClientName,
			state?.Identifier, Identifier,
			state?.Stream, _options.AgentWorkspace.Stream,
			state?.Changelist, changeNum,
			state?.ShelvedChangelist, shelveChangeNum,
			streamViewChanged,
			isClientNameChange,
			isDirty);

		if (streamViewChanged)
		{
			_logger.LogInformation("Stream view changed (hash: {PrevHash} -> {NewHash}) - will handle via smart sync",
				state?.StreamViewHash is { Length: > 0 } prevHash ? prevHash.Substring(0, Math.Min(8, prevHash.Length)) : "null",
				currentViewHash.Substring(0, Math.Min(8, currentViewHash.Length)));
		}

		if (isDirty)
		{
			_logger.LogInformation("Wiping the workspace and re-syncing from scratch. Reason(s): {Reasons}", String.Join("; ", dirtyReasons));

			using TelemetrySpan deleteSpan = _tracer.StartActiveSpan($"{nameof(PerforceMaterializer)}.{nameof(SyncAsync)}.Delete");
			using ILoggerProgress status = _logger.BeginProgressScope("Deleting local workspace files...");
			Stopwatch deleteTimer = Stopwatch.StartNew();

			if (Directory.Exists(_workspaceDir.FullName))
			{
				Parallel.ForEach(DirectoryReference.EnumerateFiles(_workspaceDir, "*", SearchOption.AllDirectories), new() { MaxDegreeOfParallelism = _options.MaxFileConcurrency }, f => FileUtils.ForceDeleteFile(f, usePosixFallback: true, _logger));
				FileUtils.ForceDeleteDirectory(_workspaceDir, usePosixFallback: true, _logger);
			}
			Directory.CreateDirectory(_workspaceDir.FullName);
			status.Progress = $"({deleteTimer.Elapsed.TotalSeconds:0.0}s)";
		}

		(ClientRecord client, bool clientWasCreated) = await CreateOrUpdateClientAsync(isDirty, cancellationToken);
		
		_logger.LogInformation("Using client {ClientName} (Host: {HostName}, Stream: {StreamName}, Type: {Type}, Root: {Path}, Recreated: {Recreated})",
			client.Name, client.Host, client.Stream, client.Type, client.Root, clientWasCreated);

		// Variables expected to be set for UAT/BuildGraph when Perforce is enabled (-P4 flag is set) 
		EnvironmentVariables = new Dictionary<string, string>()
		{
			["uebp_PORT"] = _options.AgentWorkspace.ServerAndPort,
			["uebp_USER"] = _options.AgentWorkspace.UserName,
			["uebp_CLIENT"] = client.Name,
			["uebp_CLIENT_ROOT"] = $"//{client.Name}",
			["P4CLIENT"] = client.Name,
			["P4USER"] = _options.AgentWorkspace.UserName,
		};
		
		_perforceWithClient = await PerforceConnection.CreateAsync(_perforceSettings, _logger);
		await RevertInternalAsync(_perforceWithClient, cancellationToken);

		// Track import errors to prevent skipping final sync if imports failed
		List<string> importErrors = [];

		// Set when a reconcile branch only CLEARS have records (sync -k #none) and relies on the
		// final sync to re-fetch. If that happens we must never take the canSkipFinalSync shortcut,
		// regardless of how streamViewChanged was computed.
		bool reconcileDeferredToFinalSync = false;

		if ((clientWasCreated || isClientNameChange) && !isDirty && state != null)
		{
			using TelemetrySpan deleteSpan = _tracer.StartActiveSpan($"{nameof(PerforceMaterializer)}.{nameof(SyncAsync)}.Flush");
			using ILoggerProgress status = _logger.BeginProgressScope($"Flushing client to CL {state.Changelist} (p4 sync -k)");
			Stopwatch flushTimer = Stopwatch.StartNew();

			// Flush main workspace to the old CL
			await _perforceWithClient.SyncQuietAsync(EpicGames.Perforce.SyncOptions.KeepWorkspaceFiles, -1, $"@{state.Changelist}", cancellationToken);

			// Reconcile the stream view against what was previously synced.
			// The blanket "p4 sync -k" above told the new edge it already has every file in the CURRENT
			// view at the old CL. That is wrong for any path added to the view (or whose import @CL
			// changed) since the last sync: those files are not physically present, so we must correct
			// the have table / fetch only the affected delta - never re-sync the unchanged bulk.
			//
			// Parse the current view defensively: PerforceViewMap.Parse throws on a malformed line, and
			// a parse failure must not abort the whole sync. On failure, treat the view as changed and
			// let the (always-run) final sync sort it out.
			List<(string SyncPath, long? PinnedCl)> currentViewEntries;
			List<(string SyncPath, long? PinnedCl)> currentEntriesRaw;
			List<(string SyncPath, long? PinnedCl)> currentChangeViewEntries;
			try
			{
				currentViewEntries = ParseIncludeEntries(_streamView);
				// Pins live in ChangeView, not in the View (see InitializeAsync). Append them AFTER the
				// View entries: the last-wins collapse then gives a pin precedence over the same path's
				// unpinned View mapping.
				currentChangeViewEntries = ParseChangeViewEntries(_streamChangeView);
				currentEntriesRaw = [.. currentViewEntries];
				currentEntriesRaw.AddRange(currentChangeViewEntries);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to parse current stream view; treating as changed and relying on the final sync");
				currentViewEntries = [];
				currentEntriesRaw = [];
				currentChangeViewEntries = [];
				streamViewChanged = true;
				currentViewParseFailed = true; // never let an empty parse result drive removed-path deletion
			}

			// Previous view: prefer the full view captured in state. Older state files predate the
			// StreamView field; fall back to the @CL imports we did capture so the (huge) root import
			// still delta-syncs, and refresh unpinned paths defensively below. state.StreamView is
			// persisted/disk data, so guard its parse too.
			bool havePreviousView = state.StreamView is { Count: > 0 };
			IEnumerable<(string SyncPath, long? PinnedCl)> previousList;
			List<(string SyncPath, long? PinnedCl)> previousViewEntries;
			List<(string SyncPath, long? PinnedCl)> previousChangeViewEntries;
			try
			{
				// Same ordering rule as for the current entries: ChangeView pins come last and win.
				// States written before StreamChangeView existed add no pin entries here; the reconcile
				// below treats their pins as an unknown baseline (previousPinUnknown).
				previousViewEntries = havePreviousView ? ParseIncludeEntries(state.StreamView) : [];
				previousChangeViewEntries = ParseChangeViewEntries(state.StreamChangeView);
				previousList = havePreviousView
					? previousViewEntries.Concat(previousChangeViewEntries)
					: (state.ImportsWithCLs ?? new List<ImportWithCL>()).Select(x => (SyncPath: x.ClientPath, PinnedCl: (long?)x.Changelist)).Concat(previousChangeViewEntries);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to parse previous stream view from state; treating view as changed");
				previousList = [];
				previousViewEntries = [];
				previousChangeViewEntries = [];
				havePreviousView = false;
				streamViewChanged = true;
			}

			// Perforce view semantics are last-match-wins: when a path appears more than once the LAST
			// entry takes precedence (a naive First() would pick the overridden entry and select the
			// wrong reconcile branch).
			Dictionary<string, long?> previousEntries = ToLastWinsMap(previousList);
			if (havePreviousView)
			{
				AddUnpinnedEntriesForAddedPins(previousEntries, previousViewEntries, currentChangeViewEntries);
			}

			// Removed pins get a current-side counterpart so they reconcile as pinned->unpinned instead
			// of falling to removed-path cleanup, which deletes and re-downloads the subtree. Skip this
			// when the current view failed to parse: an empty parse must not fake "unpinned".
			if (!currentViewParseFailed)
			{
				AddUnpinnedEntriesForRemovedPins(currentEntriesRaw, currentViewEntries, currentChangeViewEntries, previousChangeViewEntries);
			}

			// Collapse duplicate current paths the same way so each syncable path is reconciled once,
			// with last-match-wins precedence consistent with previousEntries.
			List<(string SyncPath, long? PinnedCl)> currentEntries = currentEntriesRaw
				.GroupBy(x => x.SyncPath, StringComparer.OrdinalIgnoreCase)
				.Select(g => (SyncPath: g.Key, PinnedCl: g.Last().PinnedCl))
				.ToList();

			if (currentEntries.Count > 0)
			{
				_logger.LogInformation("Reconciling {Count} stream view path(s) after flush", currentEntries.Count);

				foreach ((string syncPath, long? currentCl) in currentEntries)
				{
					try
					{
						if (previousEntries.TryGetValue(syncPath, out long? previousCl))
						{
							if (previousCl != currentCl)
							{
								// State files written before StreamChangeView existed do not record which pin
								// produced the disk content. Reconcile the exact snapshot once, so workspaces
								// poisoned before the upgrade become clean.
								bool previousPinUnknown = state.StreamChangeView == null && previousCl == null && currentCl != null;
								(long previousDiskCl, long currentDiskCl, bool needsForceSync) = GetPinTransitionCorrection(previousCl, currentCl, state.Changelist);
								if (previousPinUnknown || needsForceSync)
								{
									// The current ChangeView hides the old snapshot, so no flush can make the have
									// table match the disk. A force sync alone is not enough: files that exist only
									// in the old snapshot have no have record and stay on disk. Delete them explicitly.
									if (previousPinUnknown)
									{
										previousDiskCl = state.Changelist;
										_logger.LogInformation("  Import pin baseline unknown: {Path} -> @{NewCL} (reconciling historical files and force syncing)", syncPath, currentDiskCl);
									}
									else
									{
										_logger.LogInformation("  Import pin moved backward: {Path} @{PrevCL} -> @{NewCL} (reconciling stale files and force syncing)", syncPath, previousCl, currentCl);
									}

									// Clear the have records first. The blanket flush claimed this path under the new
									// pin without writing files, and the plain final sync trusts have. With have cleared,
									// the final sync repairs any failure below. Without it, the poisoned records become
									// permanent once the new pin is saved as the baseline.
									await _perforceWithClient.SyncQuietAsync(EpicGames.Perforce.SyncOptions.KeepWorkspaceFiles, -1, $"{syncPath}#none", cancellationToken);
									int removedFileCount = await RemoveFilesAbsentFromPinSnapshotAsync(
										syncPath, previousDiskCl, currentDiskCl, state.StreamView, previousPinUnknown, cancellationToken);
									List<SyncSummaryRecord> rollbackSummaries = await _perforceWithClient.SyncQuietAsync(
										EpicGames.Perforce.SyncOptions.Force, -1, _options.SyncThreads, _options.SyncBatch, _options.SyncBatchSize,
										-1, -1, $"{syncPath}@{currentDiskCl}", cancellationToken);
									_logger.LogInformation("    Removed {RemovedFileCount} stale file(s); synced {FileCount} file(s)", removedFileCount, rollbackSummaries.Sum(x => x.TotalFileCount));
								}
								else if (previousDiskCl != currentDiskCl)
								{
									// The new view can still see the old snapshot. Flush the have table to match the
									// disk, then sync only the delta. This handles forward pin moves and pin removal
									// without losing deletion information.
									_logger.LogInformation("  Import pin changed: {Path} @{PrevCL} -> @{NewCL} (flushing to @{PreviousDiskCL}, syncing to @{CurrentDiskCL})", syncPath, previousCl, currentCl, previousDiskCl, currentDiskCl);
									await _perforceWithClient.SyncQuietAsync(EpicGames.Perforce.SyncOptions.KeepWorkspaceFiles, -1, $"{syncPath}@{previousDiskCl}", cancellationToken);

									List<SyncSummaryRecord> syncSummaries = await _perforceWithClient.SyncQuietAsync(
										EpicGames.Perforce.SyncOptions.None, -1, _options.SyncThreads, _options.SyncBatch, _options.SyncBatchSize,
										-1, -1, $"{syncPath}@{currentDiskCl}", cancellationToken);
									_logger.LogInformation("    Synced {FileCount} file(s)", syncSummaries.Sum(x => x.TotalFileCount));
								}
								else
								{
									_logger.LogInformation("  Import pin changed: {Path} @{PrevCL} -> @{NewCL}; disk already matches @{DiskCL}", syncPath, previousCl, currentCl, currentDiskCl);
								}
							}
						}
						else if (!havePreviousView)
						{
							// No previous view to diff against. Two sub-cases:
							//
							//  - PURE UPGRADE (no prior hash either): this build is the first to write
							//    StreamView/StreamViewHash, so streamViewChanged is true only by assumption, not
							//    because we detected a change. Clearing have here would fire "sync -k #none" for
							//    EVERY view path - including the large root engine import - and the final sync
							//    would re-download the entire view. On a fleet whose first post-deploy operation
							//    is an edge switch, that is a mass re-sync across many machines at once. We have
							//    no signal that any path actually changed, so trust the blanket "sync -k @oldCL"
							//    flush above (it correctly claims everything previously synced); the new-format
							//    state written this run gives the NEXT edge switch full delta info. Trade-off: a
							//    brand-new view path added at the exact moment of this first upgrade edge switch
							//    is picked up on the next view-changing sync rather than now - a rare, self-
							//    correcting corner, deliberately preferred over a fleet-wide re-download.
							//
							//  - DETECTED CHANGE, NO DETAIL (prior hash present and differs, but no view list):
							//    we know the view changed but can't diff per-path, so conservatively clear this
							//    path and let the final sync refetch. (In production SaveStateAsync always writes
							//    hash + view together, so this only arises from intermediate/hand-written state.)
							if (detectedRealViewChange)
							{
								_logger.LogInformation("  Untracked path (view change detected, no per-path detail): {Path} (p4 sync -k #none; fetched by final sync)", syncPath);
								await _perforceWithClient.SyncQuietAsync(EpicGames.Perforce.SyncOptions.KeepWorkspaceFiles, -1, $"{syncPath}#none", cancellationToken);
								reconcileDeferredToFinalSync = true;
							}
							else
							{
								_logger.LogInformation("  Upgrade (no previous view, no prior hash) for {Path}: trusting flush, not clearing have records to avoid mass re-sync", syncPath);
							}
						}
						else if (currentCl != null)
						{
							// Newly-added pinned import - force sync just this path (ignores the poisoned have table)
							_logger.LogInformation("  New import: {Path} @{CL} (force syncing)", syncPath, currentCl);
							List<SyncSummaryRecord> syncSummaries = await _perforceWithClient.SyncQuietAsync(
								EpicGames.Perforce.SyncOptions.Force, -1, _options.SyncThreads, _options.SyncBatch, _options.SyncBatchSize,
								-1, -1, $"{syncPath}@{currentCl}", cancellationToken);
							_logger.LogInformation("    Synced {FileCount} file(s)", syncSummaries.Sum(x => x.TotalFileCount));
						}
						else
						{
							// Newly-added unpinned share/import - clear the poisoned have records (no transfer);
							// the final sync fetches exactly this path at the target changelist.
							_logger.LogInformation("  New path: {Path} (p4 sync -k #none; fetched by final sync)", syncPath);
							await _perforceWithClient.SyncQuietAsync(EpicGames.Perforce.SyncOptions.KeepWorkspaceFiles, -1, $"{syncPath}#none", cancellationToken);
							reconcileDeferredToFinalSync = true;
						}
					}
					catch (OperationCanceledException)
					{
						// Cancellation must abort promptly, not be downgraded to a logged import error.
						throw;
					}
					catch (Exception ex)
					{
						string errorMsg = $"Failed to reconcile view path {syncPath}: {ex.Message}";
						_logger.LogError(ex, "  Failed to reconcile view path {SyncPath}", syncPath);
						importErrors.Add(errorMsg);
						// Continue processing remaining paths
					}
				}
			}

			// Handle removed paths - sync them to #none to remove stale files. This runs even when the
			// current view is genuinely empty (every path removed), so it must NOT be nested under the
			// currentEntries.Count > 0 guard above.
			//
			// Act only when we have the FULL previous view AND the current view actually parsed. Two guards:
			//  - !currentViewParseFailed: if the current view failed to parse, currentEntries is empty NOT
			//    because paths were removed but because we couldn't read them. Treating that as "all paths
			//    removed" and issuing a non -k "#none" sync per path would PHYSICALLY DELETE the whole
			//    workspace. Never delete on a parse failure - rely on the final sync instead.
			//  - havePreviousView: in the upgrade fallback previousEntries was rebuilt from pinned imports
			//    alone, so a path missing from the current view may be an uncaptured share, not a removal.
			if (havePreviousView && !currentViewParseFailed)
			{
				HashSet<string> currentSyncPaths = new(currentEntries.Select(x => x.SyncPath), StringComparer.OrdinalIgnoreCase);
				List<string> removedPaths = previousEntries.Keys.Where(x => !currentSyncPaths.Contains(x)).ToList();
				if (removedPaths.Count > 0)
				{
					_logger.LogInformation("Processing {Count} removed view path(s)", removedPaths.Count);
					foreach (string removed in removedPaths)
					{
						try
						{
							_logger.LogInformation("  Removing path: {Path} (syncing to #none)", removed);
							List<SyncSummaryRecord> syncSummaries = await _perforceWithClient.SyncQuietAsync(
								EpicGames.Perforce.SyncOptions.None, -1, _options.SyncThreads, _options.SyncBatch, _options.SyncBatchSize,
								-1, -1, $"{removed}#none", cancellationToken);
							_logger.LogInformation("    Removed {FileCount} file(s)", syncSummaries.Sum(x => x.TotalFileCount));
						}
						catch (OperationCanceledException)
						{
							throw;
						}
						catch (Exception ex)
						{
							string errorMsg = $"Failed to remove view path {removed}: {ex.Message}";
							_logger.LogError(ex, "  Failed to remove view path {RemovedPath}", removed);
							importErrors.Add(errorMsg);
							// Continue processing remaining paths
						}
					}
				}
			}
			else if (currentViewParseFailed && previousEntries.Count > 0)
			{
				_logger.LogWarning("Skipping removed-path cleanup: current stream view failed to parse - not deleting any files (final sync will reconcile)");
			}
			else if (previousEntries.Count > 0)
			{
				_logger.LogInformation("Skipping removed-path cleanup: previous stream view not fully known (upgrade from old state)");
			}

			// Report any reconciliation errors but don't fail the entire sync
			if (importErrors.Count > 0)
			{
				_logger.LogWarning("Completed view reconciliation with {ErrorCount} error(s). Continuing with main sync.", importErrors.Count);
			}

			status.Progress = $"({flushTimer.Elapsed.TotalSeconds:0.0}s)";
		}

		// If syncing to latest we need find the actual change number
        if (changeNum == IWorkspaceMaterializer.LatestChangeNumber)
        {
			List<ChangesRecord> changesRecords = await _perforceWithClient.GetChangesAsync(ChangesOptions.None,  1, ChangeStatus.Submitted, new List<string> {$"//{client.Name}/..."}, cancellationToken);
			if (changesRecords.Count == 0)
			{
				throw new Exception("No change records returned when looking up latest change number");
			}
			
			changeNum = changesRecords[0].Number;
		}

		_lastSyncedChangeNum = changeNum;
		AddClientViewToLogger();

		await SaveStateAsync(TransactionStatus.Dirty, client.Name, changeNum, shelveChangeNum, [], cancellationToken);

		// Optimization: Skip final sync if flush optimization already got us to the correct state
		// This happens when: edge switch, same CL, no view changes (or import changes were handled above)
		bool canSkipFinalSync = (clientWasCreated || isClientNameChange)
			&& !isDirty
			&& state != null
			&& state.Changelist == changeNum
			&& shelveChangeNum == 0  // Never skip if there are shelved changes
			&& !streamViewChanged  // Never skip if view changed - new files may be needed
			&& !reconcileDeferredToFinalSync  // Never skip if a reconcile branch cleared have records for the final sync to refetch
			&& importErrors.Count == 0;  // Never skip if import sync had errors

		if (canSkipFinalSync)
		{
			_logger.LogInformation("Skipping final sync - workspace already at CL {ChangeNum} after flush optimization", changeNum);
		}
		else
		{
			using TelemetrySpan syncSpan = _tracer.StartActiveSpan($"{nameof(PerforceMaterializer)}.{nameof(SyncAsync)}.Sync");
			using ILoggerProgress status = _logger.BeginProgressScope("Syncing files...");
			Stopwatch syncTimer = Stopwatch.StartNew();
			
			string changeNumStr = "@" + changeNum;
			string shelveStr = shelveChangeNum > 0 ? $" with shelved CL {shelveChangeNum}" : "";
			_logger.LogInformation("Syncing CL {ChangeNum}{Shelve} ... (Threads: {Threads} Batch: {Batch} BatchSize: {BatchSize})",
				changeNumStr, shelveStr, _options.SyncThreads, _options.SyncBatch, _options.SyncBatchSize);

			List<SyncSummaryRecord> syncSummaries = await _perforceWithClient.SyncQuietAsync(
				EpicGames.Perforce.SyncOptions.None, -1, _options.SyncThreads, _options.SyncBatch, _options.SyncBatchSize,
				-1, -1, changeNumStr, cancellationToken);

			long totalFileCount = syncSummaries.Sum(x => x.TotalFileCount);
			long totalFileSize = syncSummaries.Sum(x => x.TotalFileSize);
			double totalFileSizeMb = Math.Round(totalFileSize / (1024.0 * 1024.0), 1);
			double filesPerSecond = Math.Round(totalFileCount / syncTimer.Elapsed.TotalSeconds, 1);
			double dataPerSecond = Math.Round(totalFileSizeMb / syncTimer.Elapsed.TotalSeconds, 1);
			_logger.LogInformation("Synced {FileCount} files. {FileSizeMb:F2} MB ({FileSize} bytes). {FilesPerSecond} files/s. {DataPerSecond} MB/s",
				totalFileCount, totalFileSizeMb, totalFileSize, filesPerSecond, dataPerSecond);
			syncSpan.SetAttribute("horde.pm.file_count", totalFileCount);
			syncSpan.SetAttribute("horde.pm.file_size", totalFileSize);
			status.Progress = $"({syncTimer.Elapsed.TotalSeconds:0.0}s)";
		}

		if (shelveChangeNum > 0)
		{
			await UnshelveAsync(_perforceWithClient, client, changeNum, shelveChangeNum, cancellationToken);
		}
		else
		{
			await SaveStateAsync(TransactionStatus.Clean, client.Name, changeNum, shelveChangeNum, [], cancellationToken);
		}
	}
	
	/// <inheritdoc/>
	public async Task FinalizeAsync(CancellationToken cancellationToken)
	{
		if (_perforceWithClient != null)
		{
			await RevertInternalAsync(_perforceWithClient, cancellationToken);
			if (_lastSyncOptions is { RemoveUntracked: true })
			{
				await CleanAsync(_perforceWithClient, cancellationToken);
			}
		}
	}

	/// <inheritdoc/>
	public async Task ConformAsync(bool removeUntrackedFiles, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(PerforceMaterializer)}.{nameof(ConformAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope("Conforming...");
		
		await InitializeAsync(cancellationToken);

		// Sync from scratch again. Any files are reverted by SyncAsync
		// TODO: Call ResetState() to ensure a complete sync is performed?
		SyncOptions syncOptions = new () { RemoveUntracked = removeUntrackedFiles };
		await SyncAsync(IWorkspaceMaterializer.LatestChangeNumber, 0, syncOptions, cancellationToken);
		
		if (removeUntrackedFiles && !_isFreshSync)
		{
			if (_perforceWithClient != null)
			{
				await CleanAsync(_perforceWithClient, cancellationToken);
			}
			else
			{
				_logger.LogWarning("Cannot clean: Perforce client not initialized after sync");
			}
		}
	}

	/// <inheritdoc/>
	public async Task<int> PreserveTrackedFilesAsync(HashSet<FileReference> files, ILogger logger, CancellationToken cancellationToken)
	{
		if (files.Count == 0)
		{
			return 0;
		}

		if (_perforceWithClient == null)
		{
			logger.LogError("Perforce client not initialized; cannot verify tracked status, preserving all {Count} candidate files", files.Count);
			int preservedAll = files.Count;
			files.Clear();
			return preservedAll;
		}

		List<FileReference> fileList = files.ToList();
		List<WorkspaceFile> dirtyFiles = new();
		HashSet<FileReference> trackedFiles = new();

		const int BatchSize = 1024;

		for (int batchIndex = 0; batchIndex < fileList.Count; batchIndex += BatchSize)
		{
			int batchCount = Math.Min(BatchSize, fileList.Count - batchIndex);
			List<FileReference> batch = fileList.GetRange(batchIndex, batchCount);

			try
			{
				// Run fstat on the batch to check if files are tracked in the depot.
				// Use OnlyMapped to filter to files in the client view.
				// Don't use OnlyHave because modified files may not be in the have table.
				// Use ClientFileInPerforceSyntax so ClientFile is //clientname/path and Path is the local path.
				await foreach (FStatRecord record in _perforceWithClient.FStatAsync(FStatOptions.OnlyMapped | FStatOptions.ClientFileInPerforceSyntax, batch.Select(f => f.FullName).ToArray(), cancellationToken))
				{
					RecordTrackedFile(record, trackedFiles, dirtyFiles, logger);
				}
			}
			catch (Exception ex)
			{
				// A batch can fail on a single poison path, so retry file-by-file to recover what we can.
				logger.LogError(ex, "Failed to check Perforce status for batch of {Count} files; retrying individually", batchCount);

				HashSet<FileReference> verifiedFiles = new();

				try
				{
					foreach (FileReference file in batch)
					{
						await foreach (PerforceResponse<FStatRecord> response in _perforceWithClient.TryFStatAsync(FStatOptions.OnlyMapped | FStatOptions.ClientFileInPerforceSyntax, file.FullName, cancellationToken))
						{
							if (response.Succeeded)
							{
								verifiedFiles.Add(file);
								RecordTrackedFile(response.Data, trackedFiles, dirtyFiles, logger);
							}
						}
					}

					// Preserve anything we couldn't verify. Verified-untracked files stay in the set to be deleted; verified-tracked files are preserved via trackedFiles below.
					List<FileReference> unverified = batch.Where(f => !verifiedFiles.Contains(f)).ToList();
					if (unverified.Count > 0)
					{
						logger.LogWarning("Could not verify tracked status of {Count} files; preserving them", unverified.Count);
						files.ExceptWith(unverified);
					}
				}
				catch (Exception retryEx)
				{
					logger.LogError(retryEx, "Per-file Perforce status check failed; preserving batch");
					files.ExceptWith(batch);
				}
			}
		}

		files.ExceptWith(trackedFiles);

		await AppendDirtyFilesAsync(dirtyFiles, cancellationToken);

		int preserved = fileList.Count - files.Count;
		logger.LogInformation("PerforceMaterializer: preserved {Preserved} tracked files out of {Total}", preserved, fileList.Count);
		return preserved;
	}

	/// <summary>
	/// If the fstat record is a tracked depot file, adds it to <paramref name="trackedFiles" /> and
	/// queues it in <paramref name="dirtyFiles" /> for restoration on the next sync.
	/// </summary>
	private static void RecordTrackedFile(FStatRecord record, HashSet<FileReference> trackedFiles, List<WorkspaceFile> dirtyFiles, ILogger logger)
	{
		if (String.IsNullOrEmpty(record.DepotFile) || String.IsNullOrEmpty(record.ClientFile) || String.IsNullOrEmpty(record.Path))
		{
			return;
		}

		// A file deleted at head is never in the have table (syncing a delete revision removes the have
		// record), so there is no live revision to restore. Leave it in the candidate set to be cleaned
		// up as untracked. If have > 0 the synced revision is still live (head has moved past it) and
		// is restorable, so it stays tracked.
		if (record.HaveRevision == 0 && (record.HeadAction is FileAction.Delete or FileAction.MoveDelete))
		{
			return;
		}

		FileReference trackedFile;
		try
		{
			trackedFile = new FileReference(record.Path);
		}
		catch (Exception ex)
		{
			logger.LogWarning(ex, "Skipping tracked file with unparseable path: {Path}", record.Path);
			return;
		}

		if (trackedFiles.Add(trackedFile))
		{
			dirtyFiles.Add(new WorkspaceFile(record.ClientFile, record.Path));
		}
	}

	/// <summary>
	/// Appends modified source-controlled files to the dirty-file list. These will be force-synced back
	/// to the depot version on the next sync (see <see cref="RevertInternalAsync" />), without marking
	/// the whole workspace dirty.
	/// </summary>
	/// <param name="dirtyFiles">Files to record as dirty (client-syntax + local path pairs)</param>
	/// <param name="cancellationToken">Cancellation token</param>
	private async Task AppendDirtyFilesAsync(List<WorkspaceFile> dirtyFiles, CancellationToken cancellationToken)
	{
		if (dirtyFiles.Count == 0 || _perforceSettings == null)
		{
			return;
		}

		// Load current state and append to DirtyFiles
		State? state = await LoadStateAsync(cancellationToken);
		if (state == null)
		{
			_logger.LogWarning("Cannot mark files as dirty: workspace state not found");
			return;
		}

		// Dedupe against any dirty files already recorded (e.g. from an unshelve). By the
		// time this runs RevertInternalAsync has normally already consumed those, so this is usually empty.
		List<WorkspaceFile> allDirtyFiles = state.DirtyFiles.ToList();
		HashSet<string> existingClientFiles = allDirtyFiles.Select(x => x.ClientFile).ToHashSet(StringComparer.OrdinalIgnoreCase);

		foreach (WorkspaceFile wf in dirtyFiles)
		{
			if (existingClientFiles.Add(wf.ClientFile))
			{
				allDirtyFiles.Add(wf);
			}
		}

		await SaveStateAsync(state.Status, state.Client, state.Changelist, state.ShelvedChangelist, allDirtyFiles, cancellationToken);

		_logger.LogInformation("Marked {Count} files as dirty (total dirty files: {Total})", dirtyFiles.Count, allDirtyFiles.Count);
	}

	/// <summary>
	/// Replays the effects of unshelving a changelist
	/// But clobbering files in the workspace rather than actually unshelving them.
	/// This to prevent problems with multiple machines locking them.
	/// </summary>
	public async Task UnshelveAsync(IPerforceConnection perforce, ClientRecord client, int changeNum, int shelveChangeNum, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(PerforceMaterializer)}.{nameof(UnshelveAsync)}");
			
		// Need to mark those files as dirty - update the workspace with those files 
		// Delete is fine, but need to flag anything added
		Stopwatch timer = Stopwatch.StartNew();
		_logger.LogInformation("Unshelving changelist {Change}...", shelveChangeNum);

		// Query the contents of the shelved changelist
		List<DescribeRecord> records = await perforce.DescribeAsync(DescribeOptions.Shelved, -1, [shelveChangeNum], cancellationToken);
		if (records.Count != 1)
		{
			_logger.LogWarning("Changelist {Change} is not shelved (describe returned {Count} records); skipping unshelve", shelveChangeNum, records.Count);
			await SaveStateAsync(TransactionStatus.Clean, client.Name, changeNum, 0, [], cancellationToken);
			return;
		}
		DescribeRecord lastRecord = records[0];
		if (lastRecord.Files.Count == 0)
		{
			_logger.LogWarning("Changelist {Change} does not contain any shelved files; skipping unshelve", shelveChangeNum);
			await SaveStateAsync(TransactionStatus.Clean, client.Name, changeNum, 0, [], cancellationToken);
			return;
		}

		// Query the location of each file
		List<PerforceResponse<WhereRecord>> whereResponseList = await perforce.TryWhereAsync(lastRecord.Files.Select(x => x.DepotFile).ToArray(), cancellationToken).ToListAsync(cancellationToken);
		Dictionary<string, WhereRecord> whereRecords = whereResponseList.Where(x => x.Succeeded).Select(x => x.Data).ToDictionary(x => x.DepotFile, x => x, StringComparer.OrdinalIgnoreCase);

		// Parse out all the list of deleted and modified files
		List<WhereRecord> deleteFiles = [];
		List<WhereRecord> writeFiles = [];
		foreach (DescribeFileRecord fileRecord in lastRecord.Files)
		{
			if (!whereRecords.TryGetValue(fileRecord.DepotFile, out WhereRecord? whereRecord))
			{
				_logger.LogInformation("Unable to get location of {File} in current workspace; ignoring.", fileRecord.DepotFile);
				continue;
			}

			switch (fileRecord.Action)
			{
				case FileAction.Delete:
				case FileAction.MoveDelete:
					deleteFiles.Add(whereRecord);
					break;
				case FileAction.Add:
				case FileAction.Edit:
				case FileAction.MoveAdd:
				case FileAction.Branch:
				case FileAction.Integrate:
					writeFiles.Add(whereRecord);
					break;
				case FileAction.Unknown:
					_logger.LogWarning("Ignoring file {File} with unknown action in shelved CL {Change}", fileRecord.DepotFile, shelveChangeNum);
					break;
				case FileAction.None:
				case FileAction.Purge:
				case FileAction.Archive:
				case FileAction.Import:
				default:
					throw new Exception($"Unknown action '{fileRecord.Action}' for shelved file {fileRecord.DepotFile}");
			}
		}

		List<WorkspaceFile> dirtyFiles = writeFiles
			.Concat(deleteFiles)
			.Select(x => new WorkspaceFile(x.ClientFile, x.Path))
			.ToList();

		if (dirtyFiles.Count == 0)
		{
			_logger.LogInformation("No actionable files in shelved CL {Change}, skipping unshelve", shelveChangeNum);
			await SaveStateAsync(TransactionStatus.Clean, client.Name, changeNum, 0, [], cancellationToken);
			return;
		}

		await SaveStateAsync(TransactionStatus.Dirty, client.Name, changeNum, shelveChangeNum, dirtyFiles, cancellationToken);

		// Delete all the files
		foreach (WhereRecord deleteFile in deleteFiles)
		{
			string localPath = deleteFile.Path;
			if (File.Exists(localPath))
			{
				_logger.LogInformation("  Deleting {LocalPath}", localPath);
				FileUtils.ForceDeleteFile(localPath);
			}
		}

		// Use common paths with wild cards speed up the print operation with one call instead of many calls to print.
		_logger.LogInformation("Writing files from shelved changelist {Change}", shelveChangeNum);
		PerforceResponseList<PrintRecord> printResponse = await perforce.TryPrintAsync($"{SyncDir.FullName}{Path.DirectorySeparatorChar}...", $"//{perforce.Settings.ClientName}/...@={shelveChangeNum}", cancellationToken);
		if (!printResponse.Succeeded)
		{
			_logger.LogWarning("Unable to print shelved changelist {Change}: {Error}. Force-syncing affected files back to CL {BaseCl}.", shelveChangeNum, printResponse, changeNum);
			List<string> dirtyClientFiles = dirtyFiles
				.Select(x => $"{x.ClientFile}@{changeNum}")
				.ToList();
			await perforce.SyncAsync(EpicGames.Perforce.SyncOptions.Force, -1, _options.SyncThreads, _options.SyncBatch, _options.SyncBatchSize,
				-1, -1, dirtyClientFiles, cancellationToken).ToListAsync(cancellationToken);
			await SaveStateAsync(TransactionStatus.Clean, client.Name, changeNum, 0, [], cancellationToken);
			return;
		}

		foreach (PerforceResponse<PrintRecord> pr in printResponse.Take(MaxFilesLogged))
		{
			_logger.LogInformation("Unshelved {Action} {File}", pr.Data.Action, pr.Data.DepotFile);
		}
		if (printResponse.Count > MaxFilesLogged)
		{
			_logger.LogInformation(".. with {MoreCount} more files", printResponse.Count - MaxFilesLogged);
		}

		_logger.LogInformation("Completed in {TimeSeconds}s", $"{timer.Elapsed.TotalSeconds:0.0}");
		await SaveStateAsync(TransactionStatus.Clean, client.Name, changeNum, shelveChangeNum, dirtyFiles, cancellationToken);
	}
	
	internal static async Task<IPerforceConnection> CreatePerforceWithoutClientAsync(RpcAgentWorkspace agentWorkspace, ILogger logger, CancellationToken cancellationToken)
	{
		RpcAgentWorkspace raw = agentWorkspace;
		PerforceSettings tempSettings = new(raw.ServerAndPort, raw.UserName) { PreferNativeClient = PreferNativePerforceClient, Password = raw.Ticket };
		IPerforceConnection perforceWithoutClient = await PerforceConnection.CreateAsync(tempSettings, logger);
		
		if (raw.UserName != null)
		{
			if (!String.IsNullOrEmpty(raw.Ticket))
			{
				Environment.SetEnvironmentVariable("P4PASSWD", raw.Ticket);
			}
			if (!String.IsNullOrEmpty(raw.Password))
			{
				await perforceWithoutClient.LoginAsync(raw.Password, cancellationToken);
			}
			else
			{
				logger.LogInformation("Using locally logged in session for {UserName}", raw.UserName);
			}
		}

		return perforceWithoutClient;
	}
	
	internal static async Task<string> GetClientNameAsync(IPerforceConnection perforce, string prefix, string workspaceIdentifier, CancellationToken cancellationToken)
	{
		// Get the host name, and fill in any missing metadata about the connection
		InfoRecord info = await perforce.GetInfoAsync(InfoOptions.ShortOutput, cancellationToken);
		
		string? hostName = info.ClientHost;
		if (hostName == null)
		{
			throw new Exception("Unable to determine Perforce host name");
		}
		
		// Replace invalid characters in the workspace identifier with a '+' character
		// Append the slot index, if it's non-zero
		//			my $slot_idx = $optional_arguments->{'slot_idx'} || 0;
		//			$workspace_identifier .= sprintf("+%02d", $slot_idx) if $slot_idx;
		// If running on an edge server, append the server ID to the client name
		string edgeSuffix = String.Empty;
		if (info is { Services: not null, ServerId: not null })
		{
			string[] services = info.Services.Split(' ', StringSplitOptions.RemoveEmptyEntries);
			if (services.Any(x => x.Equals("edge-server", StringComparison.OrdinalIgnoreCase)))
			{
				edgeSuffix = $"+{info.ServerId}";
			}
		}
		
		string clientName = $"{prefix}{WorkspaceInfo.GetNormalizedHostName(hostName)}+{workspaceIdentifier}{edgeSuffix}";
		return clientName;
	}

	internal static async Task<IPerforceConnection> CreatePerforceWithClientAsync(RpcAgentWorkspace agentWorkspace, ILogger logger, CancellationToken cancellationToken)
	{
		IPerforceConnection perforceWithoutClient = await CreatePerforceWithoutClientAsync(agentWorkspace, logger, cancellationToken);
		string clientName = await GetClientNameAsync(perforceWithoutClient, "Horde+PM+", agentWorkspace.Identifier, cancellationToken);
		PerforceSettings perforceSettings = new (perforceWithoutClient.Settings) { ClientName = clientName, PreferNativeClient = PreferNativePerforceClient };
		return await PerforceConnection.CreateAsync(perforceSettings, logger);
	}

	internal async Task<IPerforceConnection> GetPerforceWithClientAsync()
	{
		if (_perforceWithClient != null)
		{
			return _perforceWithClient;
		}
		if (_perforceSettings == null)
		{
			throw new WorkspaceMaterializationException("Perforce settings/client not initialized!");
		}
		_perforceWithClient = await PerforceConnection.CreateAsync(_perforceSettings, _logger);
		return _perforceWithClient;
	}

	private async Task RevertInternalAsync(IPerforceConnection perforce, CancellationToken cancellationToken)
	{
		if (_perforceSettings == null || _perforceWithClient == null)
		{
			throw new WorkspaceMaterializationException("Perforce settings/client not initialized!");
		}
		
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(PerforceMaterializer)}.{nameof(RevertInternalAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope("Reverting files...");
		Stopwatch timer = Stopwatch.StartNew();

		State? state = await LoadStateAsync(cancellationToken);
		if (state is { DirtyFiles.Count: > 0 })
		{
			foreach (WorkspaceFile wf in state.DirtyFiles)
			{
				FileUtils.ForceDeleteFile(wf.LocalFile);
			}
			
			// When an agent is reassigned to a different edge server between jobs, DirtyFiles
			// persisted in State.json still carry the old client name prefix (e.g. //buildedge_01/...).
			// Remap them to the current client so the force-sync targets the right workspace.
			string oldClientPrefix = $"//{state.Client}/";
			string newClientPrefix = $"//{_perforceSettings!.ClientName}/";
			List<string> dirtyClientFiles = state.DirtyFiles
				.Select(x =>
				{
					string clientFile = x.ClientFile.StartsWith(oldClientPrefix, StringComparison.Ordinal)
						? newClientPrefix + x.ClientFile[oldClientPrefix.Length..]
						: x.ClientFile;
					return $"{clientFile}@{state.Changelist}";
				})
				.ToList();
			List<SyncRecord> syncedFiles = await _perforceWithClient.SyncAsync(
				EpicGames.Perforce.SyncOptions.Force, -1, _options.SyncThreads, _options.SyncBatch, _options.SyncBatchSize,
				-1, -1, dirtyClientFiles, cancellationToken).ToListAsync(cancellationToken);
			
			foreach (SyncRecord sr in syncedFiles.Take(MaxFilesLogged))
			{
				_logger.LogInformation("Restored dirty file: {File}", sr.DepotFile);
			}
			if (syncedFiles.Count > MaxFilesLogged)
			{
				_logger.LogInformation(".. with {MoreCount} more files", syncedFiles.Count - MaxFilesLogged);
			}
			
			await SaveStateAsync(TransactionStatus.Clean, state.Client, state.Changelist, state.ShelvedChangelist, [], cancellationToken);
		}

		List<RevertRecord> revertRecords = await perforce.RevertAsync(-1, null, RevertOptions.DeleteAddedFiles, "//...", cancellationToken);
		_logger.LogInformation("Reverted {FileCount} files.", revertRecords.Count);
		
		span.SetAttribute("horde.pm.num_files", revertRecords.Count);
		status.Progress = $"({timer.Elapsed.TotalSeconds:0.0}s)";
	}

	private async Task CleanAsync(IPerforceConnection perforce, CancellationToken cancellationToken)
	{
		if (_perforceSettings == null || _perforceWithClient == null)
		{
			throw new WorkspaceMaterializationException("Perforce settings/client not initialized!");
		}
		
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(PerforceMaterializer)}.{nameof(CleanAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope("Cleaning files...");
		Stopwatch timer = Stopwatch.StartNew();

		await SaveStateAsync(TransactionStatus.Dirty, cancellationToken);
		PerforceResponseList<CleanRecord> res = await perforce.TryCleanAsync(CleanOptions.ModifiedTimes, "//...", cancellationToken);
		if (res.Succeeded)
		{
			List<CleanRecord> cleanedFiles = res.Data;
			foreach (CleanRecord cr in cleanedFiles.Take(MaxFilesLogged))
			{
				_logger.LogInformation("Cleaned file: {File} {Action}", cr.DepotFile, cr.Action);
			}
			if (cleanedFiles.Count > MaxFilesLogged)
			{
				_logger.LogInformation(".. with {MoreCount} more files", cleanedFiles.Count - MaxFilesLogged);
			}
			span.SetAttribute("horde.pm.num_files", cleanedFiles.Count);
		}
		else
		{
			PerforceError? error = res.FirstError;
			if (error != null)
			{
				_logger.LogWarning("Clean failed: {Error}", error.ToString());
				span.SetAttribute("horde.pm.clean_error", error.Data ?? "Unknown error");
			}
			else
			{
				_logger.LogWarning("Clean failed with no error details");
			}
		}
		
		await SaveStateAsync(TransactionStatus.Clean, cancellationToken);
		status.Progress = $"({timer.Elapsed.TotalSeconds:0.0}s)";
	}
	
	private async Task<(ClientRecord client, bool wasRecreated)> CreateOrUpdateClientAsync(bool forceCreate, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(PerforceMaterializer)}.{nameof(CreateOrUpdateClientAsync)}");
		if (_perforceSettings == null || _perforceWithoutClient == null)
		{
			throw new WorkspaceMaterializationException("Perforce settings/client not initialized!");
		}
		
		string clientName = _perforceSettings.ClientName!;
		string streamName = _options.AgentWorkspace.Stream;
		
		ClientRecord newClient = new (clientName, _perforceSettings.UserName, _workspaceDir.FullName)
		{
			Host = _options.HostName ?? Environment.MachineName,
			Type = "partitioned",
			Stream = streamName,
			Root = _workspaceDir.FullName,
			Options = _options.UseModTime ? ClientOptions.Clobber | ClientOptions.ModTime : ClientOptions.Clobber,
		};
		Directory.CreateDirectory(newClient.Root);
		
		using ILoggerProgress status = _logger.BeginProgressScope(forceCreate ? "Force creating client ..." : "Updating client ...");
		Stopwatch timer = Stopwatch.StartNew();
		
		bool wasRecreated = false;
		if (forceCreate)
		{
			await _perforceWithoutClient.TryDeleteClientAsync(DeleteClientOptions.None, clientName, cancellationToken);
			await _perforceWithoutClient.CreateClientAsync(newClient, cancellationToken);
			wasRecreated = true;
		}
		else
		{
			// Check if an existing and matching client exists.
			// There's no good way of doing this except checking if client's "Update" timestamp is unset or not
			ClientRecord existingClient = await _perforceWithoutClient.GetClientAsync(clientName, cancellationToken);
			bool clientExists = existingClient.Update != DateTime.MinValue;
			if (clientExists &&
				existingClient.Owner == newClient.Owner &&
				existingClient.Stream == newClient.Stream &&
				existingClient.Root == newClient.Root &&
				existingClient.Host == newClient.Host &&
				existingClient.Type == newClient.Type)
			{
				_logger.LogInformation("Found existing and matching client!");
				newClient = existingClient;
			}
			else
			{
				wasRecreated = true;
				_logger.LogInformation("Creating new client...");
				PerforceResponse createRes = await _perforceWithoutClient.TryCreateClientAsync(newClient, cancellationToken);
				if (!createRes.Succeeded)
				{
					_logger.LogInformation("Deleting and creating client...");
					await _perforceWithoutClient.TryDeleteClientAsync(DeleteClientOptions.None, clientName, cancellationToken);
					await _perforceWithoutClient.CreateClientAsync(newClient, cancellationToken);
				}
			}
		}
		
		status.Progress = $"({timer.Elapsed.TotalSeconds:0.0}s)";
		return (newClient, wasRecreated);
	}
	
	internal static string ConvertHordeViewToClientView(string hordeView, string stream, string clientName)
	{
		string exclude = "";
		string path = hordeView.TrimStart();
		bool isExclude = path[0] == '-';
		if (isExclude)
		{
			exclude = "-";
			path = path[1..]; // Strip minus
		}

		path = path[0] == '/' ? path : '/' + path;
		return $"{exclude}{stream}{path} //{clientName}{path}";
	}

	/// <summary>
	/// Parses a stream view into its include entries. The syncable depot path AND the optional @&lt;CL&gt;
	/// pin both live on the SOURCE (left) side of each view map entry. "p4 stream -o -v" maps a depot
	/// source to a stream-RELATIVE target (e.g. "//Foo/Main/... ..."), so the target is not a //... path
	/// and must NOT be used as the sync path. Exclusions are skipped. PinnedCl is null for unpinned
	/// share/import paths that follow the parent.
	/// </summary>
	private List<(string SyncPath, long? PinnedCl)> ParseIncludeEntries(IReadOnlyList<string>? view)
	{
		List<(string SyncPath, long? PinnedCl)> entries = [];

		if (view == null || view.Count == 0)
		{
			return entries;
		}

		PerforceViewMap viewMap = PerforceViewMap.Parse(view);
		foreach (PerforceViewMapEntry entry in viewMap.Entries)
		{
			if (!entry.Include)
			{
				continue; // Skip exclusions
			}

			// The syncable depot path and the optional @CL pin both live on the SOURCE (left) side.
			// Only a numeric @CL is treated as a pin; non-numeric revision specifiers (@label, @date,
			// #rev) are treated as unpinned - they don't participate in CL-delta reconciliation. The
			// revision spec is then stripped to leave a bare depot path. (long: CLs can exceed int.MaxValue.)
			string source = entry.Source.Replace('\\', '/');
			long? pinnedCl = null;
			int atIndex = source.LastIndexOf('@');
			if (atIndex > 0)
			{
				string clStr = source.Substring(atIndex + 1);
				if (long.TryParse(clStr, out long changelist) && changelist > 0)
				{
					pinnedCl = changelist;
				}
				else
				{
					_logger.LogWarning("Non-numeric revision spec on import source '{Source}'; treating as unpinned", entry.Source);
				}

				source = source.Substring(0, atIndex); // strip the revision spec to get the bare depot path
			}

			if (!source.StartsWith("//", StringComparison.Ordinal))
			{
				// The source side of a stream view should always be a //... depot path.
				_logger.LogWarning("View source path doesn't start with //: {Path}", source);
				continue;
			}

			entries.Add((source, pinnedCl));
		}

		return entries;
	}

	private List<(string ClientPath, long Changelist)> GetImportsWithChangelistSpecs()
	{
		// Pins come from ChangeView. View entries stay included in case a server emits an inline
		// @CL on a view line.
		return ParseIncludeEntries(_streamView)
			.Concat(ParseChangeViewEntries(_streamChangeView))
			.Where(x => x.PinnedCl != null)
			.Select(x => (ClientPath: x.SyncPath, Changelist: x.PinnedCl!.Value))
			.ToList();
	}

	private string ComputeStreamViewHash() => ComputeStreamViewHash(_streamView, _streamChangeView);

	// Static + view-parameterized so it can be unit tested without a live workspace.
	internal static string ComputeStreamViewHash(IReadOnlyList<string>? view, IReadOnlyList<string>? changeView = null)
	{
		bool hasView = view is { Count: > 0 };
		bool hasChangeView = changeView is { Count: > 0 };
		if (!hasView && !hasChangeView)
		{
			return string.Empty;
		}

		// Create a stable string representation of the view for hashing
		// Use explicit field serialization to ensure stability across code changes
		StringBuilder sb = new();
		if (hasView)
		{
			PerforceViewMap viewMap = PerforceViewMap.Parse(view!);
			foreach (PerforceViewMapEntry entry in viewMap.Entries)
			{
				sb.Append(entry.Include ? "+" : "-");
				sb.Append('|');
				sb.Append(entry.Source);
				sb.Append('|');
				sb.Append(entry.Target);
				sb.Append('|');
				sb.Append(entry.Wildcard ?? "");
				sb.Append('\n');
			}
		}

		// Pins appear only in ChangeView, never in the View. Hash the raw lines so any pin move,
		// add, or remove changes the hash, including lines ParseChangeViewEntries skips. An empty
		// ChangeView appends nothing: unpinned streams keep their View-only hash and see no churn.
		if (hasChangeView)
		{
			foreach (string line in changeView!)
			{
				sb.Append("@|");
				sb.Append(line.Trim());
				sb.Append('\n');
			}
		}

		// Compute SHA256 hash
		byte[] bytes = Encoding.UTF8.GetBytes(sb.ToString());
		byte[] hashBytes = System.Security.Cryptography.SHA256.HashData(bytes);

		// Convert to a hex string (uppercase, no separators)
		return Convert.ToHexString(hashBytes);
	}

	/// <summary>
	/// Parses the computed ChangeView of a stream spec into (path, pin) entries. Each line has the
	/// form "//depot/path/...@&lt;CL&gt;". Lines with non-numeric or malformed revision specs are
	/// skipped. Such lines still change the view hash, so the change is detected even though it
	/// cannot drive per-path reconciliation.
	/// </summary>
	internal static List<(string SyncPath, long? PinnedCl)> ParseChangeViewEntries(IReadOnlyList<string>? changeView)
	{
		List<(string SyncPath, long? PinnedCl)> entries = [];
		if (changeView == null)
		{
			return entries;
		}

		foreach (string line in changeView)
		{
			string text = line.Trim();
			int atIndex = text.LastIndexOf('@');
			if (atIndex > 0
				&& text.StartsWith("//", StringComparison.Ordinal)
				&& Int64.TryParse(text.Substring(atIndex + 1), out long changelist)
				&& changelist > 0)
			{
				entries.Add((text.Substring(0, atIndex), changelist));
			}
		}
		return entries;
	}

	/// <summary>
	/// Computes the effective old and new disk snapshots for a pin transition, capped at the last-synced
	/// CL. If the new snapshot is older, the current ChangeView hides part of the disk content and no
	/// flush can rebuild the have table; that transition needs stale-file cleanup plus a force sync.
	/// </summary>
	internal static (long PreviousDiskCl, long CurrentDiskCl, bool NeedsForceSync) GetPinTransitionCorrection(long? previousPin, long? currentPin, long lastSyncedCl)
	{
		long previousDiskCl = Math.Min(previousPin ?? lastSyncedCl, lastSyncedCl);
		long currentDiskCl = Math.Min(currentPin ?? lastSyncedCl, lastSyncedCl);
		return (previousDiskCl, currentDiskCl, currentDiskCl < previousDiskCl);
	}

	/// <summary>
	/// Deletes files that exist in the previous pin snapshot but not in the current one. A force sync
	/// cannot remove them, because after client recreation they have no have record. For legacy state
	/// with no recorded ChangeView, every path that ever existed up to the workspace marker is a
	/// candidate. Files that were never versioned are not touched.
	/// </summary>
	private async Task<int> RemoveFilesAbsentFromPinSnapshotAsync(
		string syncPath,
		long previousDiskCl,
		long currentDiskCl,
		IReadOnlyList<string>? previousView,
		bool previousPinUnknown,
		CancellationToken cancellationToken)
	{
		if (_perforceWithoutClient == null)
		{
			throw new WorkspaceMaterializationException("Perforce connection not initialized!");
		}

		// Unknown baseline: any path that ever existed through the marker can be on disk. Plain
		// "p4 files" (no -e) includes deleted files, one record per file. Do not use -a: it returns
		// one record per revision, which is enormous on large imports.
		FilesOptions previousOptions = previousPinUnknown ? FilesOptions.None : FilesOptions.ExcludeDeleted;
		List<FilesRecord> previousFiles = await _perforceWithoutClient.FilesAsync(previousOptions, $"{syncPath}@{previousDiskCl}", cancellationToken);
		List<FilesRecord> currentFiles = await _perforceWithoutClient.FilesAsync(FilesOptions.ExcludeDeleted, $"{syncPath}@{currentDiskCl}", cancellationToken);

		HashSet<string> currentDepotFiles = new(currentFiles.Select(x => x.DepotFile), StringComparer.Ordinal);
		List<string> removedDepotFiles = previousFiles
			.Select(x => x.DepotFile)
			.Distinct(StringComparer.Ordinal)
			.Where(x => !currentDepotFiles.Contains(x))
			.ToList();

		IReadOnlyList<string>? diskView = previousView is { Count: > 0 } ? previousView : _streamView;
		if (diskView is not { Count: > 0 })
		{
			throw new WorkspaceMaterializationException($"Cannot map stale files for {syncPath}: previous stream view is unavailable");
		}

		// Some servers emit inline revision specs in View lines. Strip them, as ParseIncludeEntries
		// does: a revision spec affects visibility, not the mapped location.
		PerforceViewMap parsedViewMap = PerforceViewMap.Parse(diskView);
		PerforceViewMap viewMap = new(parsedViewMap.Entries.Select(entry =>
		{
			string source = entry.Source;
			int atIndex = source.LastIndexOf('@');
			return new PerforceViewMapEntry(entry.Include, atIndex > 0 ? source[..atIndex] : source, entry.Target);
		}));
		HashSet<FileReference> localFiles = [];
		foreach (string depotFile in removedDepotFiles)
		{
			if (viewMap.TryMapFile(depotFile, StringComparison.OrdinalIgnoreCase, out string relativePath))
			{
				FileReference localFile = FileReference.Combine(_workspaceDir, relativePath);
				if (!localFile.IsUnderDirectory(_workspaceDir))
				{
					throw new WorkspaceMaterializationException($"Mapped stale file is outside the workspace: {depotFile} -> {localFile}");
				}
				localFiles.Add(localFile);
			}
		}

		int removedFileCount = 0;
		foreach (FileReference localFile in localFiles)
		{
			if (FileReference.Exists(localFile))
			{
				FileUtils.ForceDeleteFile(localFile, usePosixFallback: true, _logger);
				removedFileCount++;
			}
		}
		return removedFileCount;
	}

	/// <summary>
	/// A new ChangeView pin can name a subtree inherited from a broader previous View mapping, with no
	/// previous entry of its own. Add that exact key as unpinned. Otherwise the reconcile treats an
	/// on-disk subtree as a new import, and a force sync leaves files behind that the lower pin removed.
	/// </summary>
	internal static void AddUnpinnedEntriesForAddedPins(
		Dictionary<string, long?> previousEntries,
		IReadOnlyList<(string SyncPath, long? PinnedCl)> previousViewEntries,
		IReadOnlyList<(string SyncPath, long? PinnedCl)> currentChangeViewEntries)
	{
		List<string> previousPrefixes = previousViewEntries.Select(x => GetSubtreePrefix(x.SyncPath)).ToList();
		foreach ((string pinPath, long? _) in currentChangeViewEntries)
		{
			if (previousEntries.ContainsKey(pinPath))
			{
				continue;
			}

			string pinPrefix = GetSubtreePrefix(pinPath);
			if (previousPrefixes.Any(x => IsSameOrUnderSubtree(pinPrefix, x)))
			{
				previousEntries.Add(pinPath, null);
			}
		}
	}

	/// <summary>
	/// A removed pin disappears from the current ChangeView, and its depot path can match no View line.
	/// Without a current-side entry, removed-path cleanup deletes the subtree and downloads it again.
	/// When the current view still covers the whole path, append an unpinned entry so the subtree
	/// transitions in place. Paths that left the view, or are covered only in part, keep the cleanup.
	/// </summary>
	internal static void AddUnpinnedEntriesForRemovedPins(
		List<(string SyncPath, long? PinnedCl)> currentEntries,
		IReadOnlyList<(string SyncPath, long? PinnedCl)> currentViewEntries,
		IReadOnlyList<(string SyncPath, long? PinnedCl)> currentChangeViewEntries,
		IReadOnlyList<(string SyncPath, long? PinnedCl)> previousChangeViewEntries)
	{
		HashSet<string> currentPinnedPaths = new(currentChangeViewEntries.Select(x => x.SyncPath), StringComparer.OrdinalIgnoreCase);
		// Only View mappings establish coverage. A ChangeView pin can lie outside the client view;
		// counting it could synthesize an invalid path for the reconcile to sync.
		List<string> currentPrefixes = currentViewEntries.Select(x => GetSubtreePrefix(x.SyncPath)).ToList();

		foreach ((string pinPath, long? _) in previousChangeViewEntries)
		{
			if (currentPinnedPaths.Contains(pinPath))
			{
				continue; // Still pinned - the last-wins collapse reconciles it as a pin move (or a no-op)
			}

			// A pin path is covered when it equals or lies below a current View mapping; inherited pins
			// can have no View line of their own. A narrower surviving View path does not count: it covers
			// only part of the old pin, and the remainder still needs removed-path cleanup.
			string pinPrefix = GetSubtreePrefix(pinPath);
			if (currentPrefixes.Any(x => IsSameOrUnderSubtree(pinPrefix, x)))
			{
				currentEntries.Add((pinPath, null));
			}
		}
	}

	// "//Depot/Stream/..." -> "//Depot/Stream/", so prefix comparisons cover the whole subtree.
	private static string GetSubtreePrefix(string path) => path.EndsWith("/...", StringComparison.Ordinal) ? path[..^3] : path;

	// A prefix from a "/..." mapping ends with '/' and is segment-safe. Other shapes (single-file
	// or wildcard entries) must match exactly or at a '/' boundary, so "//Depot/Dev" cannot cover
	// "//Depot/Development/...".
	private static bool IsSameOrUnderSubtree(string path, string subtreePrefix)
		=> path.StartsWith(subtreePrefix, StringComparison.OrdinalIgnoreCase)
			&& (subtreePrefix.EndsWith('/') || path.Length == subtreePrefix.Length || path[subtreePrefix.Length] == '/');

	// Perforce view semantics are last-match-wins: collapse duplicate syncable (target) paths,
	// keeping the LAST entry's pin. Shared by the reconcile logic and unit tests.
	internal static Dictionary<string, long?> ToLastWinsMap(IEnumerable<(string SyncPath, long? PinnedCl)> entries)
		=> entries
			.GroupBy(x => x.SyncPath, StringComparer.OrdinalIgnoreCase)
			.ToDictionary(g => g.Key, g => g.Last().PinnedCl, StringComparer.OrdinalIgnoreCase);

	// Test hook: exercise ParseIncludeEntries against a synthetic view without a live workspace.
	internal List<(string SyncPath, long? PinnedCl)> ParseIncludeEntriesForTest(IReadOnlyList<string>? view) => ParseIncludeEntries(view);

	private Task SaveStateAsync(TransactionStatus status, string client, int changelist, int shelvedChangelist, List<WorkspaceFile> dirtyFiles, CancellationToken cancellationToken)
	{
		// Capture current imports with CLs and stream view hash for future comparisons
		List<(string ClientPath, long Changelist)> currentImportsList = GetImportsWithChangelistSpecs();
		List<ImportWithCL>? importsWithCLs = currentImportsList.Count > 0
			? currentImportsList.Select(x => new ImportWithCL(x.ClientPath, x.Changelist)).ToList()
			: null;
		string? streamViewHash = ComputeStreamViewHash();
		List<string>? streamView = _streamView != null ? [.. _streamView] : null;
		// Persisted so the reconcile can diff old and new pins. States written before this field
		// hash View-only, so pinned streams mismatch once after upgrade and get decontaminated.
		// Unpinned streams hash the same and see no churn.
		List<string>? streamChangeView = _streamChangeView != null ? [.. _streamChangeView] : null;

		State pms = new (CurrentStateVersion, status, client, Identifier, _options.AgentWorkspace.Stream, changelist, shelvedChangelist, dirtyFiles, importsWithCLs, streamViewHash, streamView, streamChangeView);
		return SaveStateAsync(pms, cancellationToken);
	}
	
	private async Task SaveStateAsync(TransactionStatus status, CancellationToken cancellationToken)
	{
		State state = await LoadStateAsync(cancellationToken) ?? new State(CurrentStateVersion, status, "<not initialized>", Identifier, _options.AgentWorkspace.Stream, -1, -1, []);
		await SaveStateAsync(state with { Status = status }, cancellationToken);
	}
	
	private async Task SaveStateAsync(State state, CancellationToken cancellationToken)
	{
		try
		{
			Directory.CreateDirectory(_metadataDir.FullName); // Ensure metadata directory exists
			string json = JsonSerializer.Serialize(state, s_jsonOptions);
			await File.WriteAllTextAsync(_stateTempFile, json, cancellationToken);
			File.Move(_stateTempFile, _stateFile, overwrite: true);
		}
		catch (Exception e)
		{
			throw new WorkspaceMaterializationException("Failed to save local workspace state", e);
		}
	}
	
	private async Task<State?> LoadStateAsync(CancellationToken cancellationToken)
	{
		try
		{
			if (!File.Exists(_stateFile))
			{
				return null;
			}

			string json = await File.ReadAllTextAsync(_stateFile, cancellationToken);
			return JsonSerializer.Deserialize<State>(json, s_jsonOptions);
		}
		catch (Exception e)
		{
			_logger.LogWarning(e, "Failed to load local workspace state");
			return null;
		}
	}

	private void AddClientViewToLogger()
	{
		if (_streamView is not null && _lastSyncedChangeNum is not null)
		{
			_perforceLogger?.AddClientView(SyncDir, PerforceViewMap.Parse(_streamView), _lastSyncedChangeNum.Value);
		}
	}

	private static int GetDefaultThreadCount(int defaultValue) => Math.Min(defaultValue, Math.Max(Environment.ProcessorCount - 1, 1));
	
	internal async Task DeleteClientForTestAsync(CancellationToken cancellationToken)
	{
		if (_perforceSettings == null || _perforceWithoutClient == null)
		{
			throw new WorkspaceMaterializationException("Perforce settings/client not initialized!");
		}
		await _perforceWithoutClient.DeleteClientAsync(DeleteClientOptions.None, _perforceSettings.ClientName!, cancellationToken);
	}
	
	internal Task<State?> LoadStateForTestAsync(CancellationToken cancellationToken)
	{
		return LoadStateAsync(cancellationToken);
	}
}

class PerforceMaterializerFactory(IServiceProvider serviceProvider) : IWorkspaceMaterializerFactory
{
	/// <inheritdoc/>
	public async Task<IWorkspaceMaterializer?> CreateMaterializerAsync(string name, RpcAgentWorkspace workspaceInfo, DirectoryReference workspaceDir, bool forAutoSdk, CancellationToken cancellationToken)
	{
		if (name.Equals(PerforceMaterializer.TypeName, StringComparison.OrdinalIgnoreCase))
		{
			Tracer tracer = serviceProvider.GetRequiredService<Tracer>();
			if (forAutoSdk)
			{
				// Use ManagedWorkspace for AutoSDK until Horde-based views are implemented in PerforceMaterializer
				ILogger<ManagedWorkspaceMaterializer> mwLogger = serviceProvider.GetRequiredService<ILogger<ManagedWorkspaceMaterializer>>();
				return await ManagedWorkspaceMaterializer.CreateAsync(workspaceInfo, workspaceDir, true, false, tracer, mwLogger, cancellationToken);
			}
			
			ILogger<PerforceMaterializer> logger = serviceProvider.GetRequiredService<ILogger<PerforceMaterializer>>();
			PerforceMaterializerOptions options = PerforceMaterializerOptions.FromMethodString(workspaceDir.FullName, workspaceInfo);
			return new PerforceMaterializer(options, tracer, logger);
		}
		return null;
	}
}
