// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.CompilerServices;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Plugin sub-service that orchestrates the Slack→deploy loop. It aggregates the registered
/// <see cref="ITravelPackageSource"/>s into one catalog (first-source-wins on identifier, D-A-2/D-A-5),
/// resolves an identifier to a <see cref="BoardingPass"/>, owns the confirmed-journey <b>queue</b>, and
/// runs one journey at a time by building a <see cref="JourneyExecution"/> for it and awaiting that run —
/// advancing the queue when it returns (D-A-19). It is the single observation facade for the journeys view: the live queue
/// (running + queued) and the on-disk <see cref="History"/> — one summary per journey id, merging live and past
/// journeys deduped by id (D-A-24, D-A-12). Events are raised on a background thread; UI consumers marshal to the Dispatcher.
/// </summary>
sealed partial class UnrealOnboardCoordinator : IUnrealOnboardCoordinator, IAsyncDisposable
{
	readonly IReadOnlyList<ITravelPackageSource> _sources;
	readonly IReadOnlyList<IPackageParser> _parsers;
	readonly IMutableTravelPackageSource? _writableSource;

	// A fresh execution per journey run (D-A-19): the instance holds the one journey it runs, and attaches itself to it.
	readonly Func<Journey, JourneyExecution> _newExecution;

	readonly IAppDirectories<UnrealOnboardPlugin> _appDirectories;
	readonly JourneyHistoryStore _historyStore;
	readonly JsonConfig<UnrealOnboardSettings> _store;
	readonly IHordeToolService _toolService;
	readonly IP4WorkspaceProvider? _workspaceProvider;
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2213", Justification = "StopAsync awaits this lifetime stop task, which drains owned work and disposes it.")]
	readonly OnboardWorkLifetime _work;
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2213", Justification = "StopCoreAsync disposes this source after accepted runs and provider work drain.")]
	readonly CancellationTokenSource _runCancellation = new CancellationTokenSource();
	readonly ILogger<UnrealOnboardCoordinator> _logger;

	readonly object _gate = new object();
	readonly List<Journey> _journeys = new List<Journey>();
	readonly Dictionary<string, TaskCompletionSource<JourneyResult>> _completions = new Dictionary<string, TaskCompletionSource<JourneyResult>>(StringComparer.OrdinalIgnoreCase);
	bool _stopping;
	Task? _stopTask;
	readonly HashSet<Task> _runs = new HashSet<Task>();

	readonly List<StateObserver> _stateObservers = new List<StateObserver>();
	readonly List<StateObserver> _addedObservers = new List<StateObserver>();
	readonly List<StateObserver> _catalogObservers = new List<StateObserver>();
	readonly List<StateObserver> _historyObservers = new List<StateObserver>();

	// The on-disk history projection: one JourneySummary per journey id, sourced from each journey.json. Dedupe is
	// inherent — one journey.json per folder maps to one summary per id, so a journey that is both live and on disk
	// occupies exactly one slot (D-A-12 keep-all). Read under _gate; the change signal fires outside it.
	readonly Dictionary<string, JourneySummary> _history = new Dictionary<string, JourneySummary>(StringComparer.OrdinalIgnoreCase);

	// The single in-flight rescan (under _gate): overlapping RefreshHistoryAsync callers coalesce to one pass so no two
	// rebuilds interleave. Cleared when the pass completes.
	Task? _rescan;

	// The journey currently running — read/written only under _gate, and the busy flag one-at-a-time sequencing keys on
	// (D-A-19). Null when idle.
	Journey? _currentJourney;

	public UnrealOnboardCoordinator(
		IEnumerable<ITravelPackageSource> sources,
		IEnumerable<IPackageParser> parsers,
		Func<Journey, JourneyExecution> newExecution,
		IAppDirectories<UnrealOnboardPlugin> appDirectories,
		JourneyHistoryStore historyStore,
		JsonConfig<UnrealOnboardSettings> store,
		IHordeToolService toolService,
		ILogger<UnrealOnboardCoordinator> logger,
		IP4WorkspaceProvider? workspaceProvider = null,
		OnboardInputPreparation? inputPreparation = null)
	{
		_sources = [.. sources];
		_parsers = [.. parsers];
		_writableSource = _sources.OfType<IMutableTravelPackageSource>().FirstOrDefault();
		_newExecution = newExecution;
		_appDirectories = appDirectories;
		_historyStore = historyStore;
		_store = store;
		_toolService = toolService;
		_logger = logger;
		_workspaceProvider = workspaceProvider;
		_inputPreparation = inputPreparation;
		_work = new OnboardWorkLifetime(logger);
	}

	/// <summary>
	/// The journeys held in memory — the running journey, the queued journeys (confirmation order), and any finished
	/// journey still being read. A finished journey is <see cref="Release">released</see> once nothing is reading its
	/// output; it stays listed through its on-disk <see cref="History"/> summary and is reconstructed on demand by
	/// <see cref="LoadPastJourney"/>, so its folder (D-A-17) is what carries it from there.
	/// </summary>
	public IReadOnlyList<Journey> Active
	{
		get
		{
			lock (_gate)
			{
				return _journeys.ToArray();
			}
		}
	}

	/// <summary>Signals state changes. Notifications can coalesce across journeys, so consumers reread their observed state.</summary>
	public event Action<Journey>? StateChanged
	{
		add => AddObserver(_stateObservers, value, journey => value?.Invoke(journey!));
		remove => RemoveObserver(_stateObservers, value);
	}

	/// <summary>Raised when the catalog changes (e.g. a file was ingested), so the catalog view reloads.</summary>
	public event Action? CatalogChanged
	{
		add => AddObserver(_catalogObservers, value, _ => value?.Invoke());
		remove => RemoveObserver(_catalogObservers, value);
	}

	/// <summary>Signals that Active changed. Consumers re-read Active because notifications can coalesce.</summary>
	public event Action<Journey>? JourneyAdded
	{
		add => AddObserver(_addedObservers, value, journey => value?.Invoke(journey!));
		remove => RemoveObserver(_addedObservers, value);
	}

	/// <summary>
	/// The journey history the journeys view binds to: one <see cref="JourneySummary"/> per journey id, sourced from
	/// each <c>journey.json</c> on disk (D-A-24). A live/in-session journey projects to the same record-backed summary
	/// as a historical one, so a journey that is both live and on disk appears once (dedupe by id, keep-all D-A-12). A
	/// still-<see cref="JourneyState.Queued"/> journey has no <c>journey.json</c> yet (D-A-17) and is absent here until
	/// it runs; it stays visible via the live/active path (<see cref="Active"/>, <see cref="JourneyAdded"/>) meanwhile.
	/// Populated by <see cref="RefreshHistoryAsync"/> and kept current per id on each state change; changes are signalled
	/// via <see cref="HistoryChanged"/>. A snapshot — the view owns and marshals its own bound collection.
	/// </summary>
	public IReadOnlyList<JourneySummary> History
	{
		get
		{
			lock (_gate)
			{
				return _history.Values.ToArray();
			}
		}
	}

	/// <summary>Raised when the history changes (rescan or a per-id refresh), so the view re-reads <see cref="History"/>.</summary>
	public event Action? HistoryChanged
	{
		add => AddObserver(_historyObservers, value, _ => value?.Invoke());
		remove => RemoveObserver(_historyObservers, value);
	}

	/// <summary>
	/// Rescans the on-disk journey history (off the UI thread via <see cref="JourneyHistoryStore.ScanAsync"/>), rebuilds
	/// the summary set, and raises <see cref="HistoryChanged"/>. Liveness is evaluated per record during the scan, so a
	/// persisted <see cref="JourneyState.Running"/> record with no live process reads <see cref="JourneyState.Failed"/>
	/// (D-A-27). Overlapping calls coalesce to one in-flight pass.
	/// </summary>
	public Task RefreshHistoryAsync(CancellationToken ct)
	{
		if (ct.IsCancellationRequested)
		{
			return Task.FromCanceled(ct);
		}
		lock (_gate)
		{
			if (_stopping)
			{
				return Task.FromException(new ObjectDisposedException(nameof(UnrealOnboardCoordinator)));
			}
			if (_rescan == null)
			{
				Dictionary<string, JourneySummary> historyAtStart = new Dictionary<string, JourneySummary>(_history, StringComparer.OrdinalIgnoreCase);
				_rescan = _work.RunAsync(token => RunRescanAsync(historyAtStart, token), CancellationToken.None);
			}
			return _rescan.WaitAsync(ct);
		}
	}

	async Task RunRescanAsync(IReadOnlyDictionary<string, JourneySummary> historyAtStart, CancellationToken ct)
	{
		// Publish this task to _rescan before its finally block can clear the field.
		await Task.Yield();
		try
		{
			IReadOnlyList<JourneySummary> scanned = await _historyStore.ScanAsync(IsLive, ct);
			lock (_gate)
			{
				MergeScan(scanned, historyAtStart);
			}
		}
		finally
		{
			lock (_gate)
			{
				_rescan = null;
			}
		}
		Notify(_historyObservers);
	}

	// Applies scan results under _gate. An existing terminal entry is authoritative and is never downgraded: terminal is
	// immutable on disk, so a scan that read a folder before its terminal write must not clobber a per-id refresh that
	// already recorded the terminal status. Ids absent from the scan are dropped (a folder removed off-app, D-A-17),
	// unless a per-id refresh added or changed them after this scan began.
	internal void MergeScan(IReadOnlyList<JourneySummary> scanned, IReadOnlyDictionary<string, JourneySummary> historyAtStart)
	{
		Dictionary<string, JourneySummary> rebuilt = new Dictionary<string, JourneySummary>(StringComparer.OrdinalIgnoreCase);
		foreach (JourneySummary summary in scanned)
		{
			rebuilt[summary.Id] = _history.TryGetValue(summary.Id, out JourneySummary? existing) && IsTerminal(existing.Status) && !IsTerminal(summary.Status)
				? existing
				: summary;
		}
		foreach (KeyValuePair<string, JourneySummary> entry in _history)
		{
			if ((!historyAtStart.TryGetValue(entry.Key, out JourneySummary? original) || original != entry.Value) && !rebuilt.ContainsKey(entry.Key))
			{
				rebuilt[entry.Key] = entry.Value;
			}
		}
		foreach (Journey journey in _journeys.Where(journey => IsTerminal(journey.State) && journey.CreatedAt != null))
		{
			rebuilt[journey.Id] = new JourneySummary(journey.Id, journey.DisplayName, journey.State, journey.CreatedAt!.Value);
		}
		_history.Clear();
		foreach (KeyValuePair<string, JourneySummary> entry in rebuilt)
		{
			_history[entry.Key] = entry.Value;
		}
	}

	// Re-reads one journey's journey.json into its summary after a state change (the run rewrites the record on
	// every transition, monotonically, so this never downgrades a terminal entry). A still-queued journey has no record
	// yet — the read returns null and the history is left unchanged, so no placeholder summary is fabricated for it.
	void RefreshSummary(string journeyId)
	{
		JourneySummary? summary = _historyStore.TryReadSummary(journeyId, IsLive);
		lock (_gate)
		{
			Journey? retained = _journeys.FirstOrDefault(journey => string.Equals(journey.Id, journeyId, StringComparison.OrdinalIgnoreCase));
			if (retained != null && IsTerminal(retained.State) && retained.CreatedAt is DateTimeOffset createdAt)
			{
				summary = new JourneySummary(retained.Id, retained.DisplayName, retained.State, createdAt);
			}
			if (summary == null)
			{
				return;
			}
			_history[summary.Id] = summary;
		}
		Notify(_historyObservers);
	}

	// Read-time liveness check the store applies per record for stale-Running detection (D-A-27) — a journey that starts
	// mid-scan is seen live rather than misread from a pre-scan snapshot.
	bool IsLive(string journeyId)
	{
		lock (_gate)
		{
			return _journeys.Any(j => string.Equals(j.Id, journeyId, StringComparison.OrdinalIgnoreCase));
		}
	}

	static bool IsTerminal(JourneyState state) => state is JourneyState.Completed or JourneyState.Failed or JourneyState.Cancelled;

	/// <summary>
	/// Loads a past journey from its on-disk folder: the persisted record (journey.json) plus its travel-package data
	/// (travel-package.json) re-parsed with the catalog's parsers (first-match) into a genuine
	/// <see cref="TravelPackage"/>, as the same <see cref="Journey"/> a live one is — with no
	/// <see cref="Journey.Execution"/> attached, since it is a settled record and not a run (Decision 6). Its
	/// <c>output.log</c> is read here, once, to seed the journey's <see cref="Journey.Output"/> — so the loaded journey
	/// carries its output the way a live one does and its readers subscribe identically. Null when the record or package
	/// data is missing/corrupt/unrecognized, so the caller surfaces a clear error. A retained terminal journey takes
	/// precedence over its record when final persistence failed. The boarding-pass ticket is never read.
	/// </summary>
	public Journey? LoadPastJourney(string journeyId)
	{
		lock (_gate)
		{
			Journey? retained = _journeys.FirstOrDefault(journey => string.Equals(journey.Id, journeyId, StringComparison.OrdinalIgnoreCase));
			if (retained != null)
			{
				return IsTerminal(retained.State) ? retained : null;
			}
		}
		JourneyRecord? record = _historyStore.TryReadRecord(journeyId, IsLive);
		if (record is null)
		{
			return null;
		}

		DirectoryReference journeyDir = JourneyPaths.JourneyDir(_appDirectories, journeyId);
		FileReference travelPackage = JourneyPaths.TravelPackage(journeyDir);
		if (!FileReference.Exists(travelPackage))
		{
			return null;
		}

		string rawJson;
		try
		{
			rawJson = FileReference.ReadAllText(travelPackage);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			_logger.LogWarning(ex, "Failed to read travel-package.json for journey {JourneyId}.", journeyId);
			return null;
		}

		foreach (IPackageParser parser in _parsers)
		{
			if (parser.TryParsePackage(record.PackageIdentifier, rawJson) is TravelPackage package)
			{
				// No legs: a past journey is never re-run (Decision 6), and resolving the package's declared set here would
				// mint per-flight-plan-session leg instances for a run that never happens. The log is read once, here,
				// because the journey it seeds is the one place its readers go for it.
				return Journey.FromRecord(record, package, Array.Empty<ResolvedLeg>(), JourneyOutputReader.Read(journeyDir), _logger);
			}
		}
		return null;
	}

	/// <summary>Returns the existing storage path. Presentation owns folder creation and reveal.</summary>
	public DirectoryReference GetJourneyDirectory(string journeyId) => JourneyPaths.JourneyDir(_appDirectories, journeyId);

	public DirectoryReference GetJourneysRootDirectory() => JourneyPaths.JourneysRoot(_appDirectories);

	// --- Persisted user state (plugin-specific store), augmenting the static catalog ---

	/// <summary>Identifiers the user has favorited (persisted across launches).</summary>
	public IReadOnlyCollection<string> Favorites => _store.Current.Favorites;

	/// <summary>Persists the full set of favorited identifiers.</summary>
	public void SaveFavorites(IEnumerable<string> identifiers) => UpdateStore(settings => settings.Favorites = identifiers.ToList());

	/// <summary>Whether the Discover "Featured" accordion is expanded (persisted across launches).</summary>
	public bool DiscoverFeaturedExpanded
	{
		get => _store.Current.DiscoverFeaturedExpanded;
		set => UpdateStore(settings => settings.DiscoverFeaturedExpanded = value);
	}

	/// <summary>Whether the Discover "Favorites" accordion is expanded (persisted across launches).</summary>
	public bool DiscoverFavoritesExpanded
	{
		get => _store.Current.DiscoverFavoritesExpanded;
		set => UpdateStore(settings => settings.DiscoverFavoritesExpanded = value);
	}

	/// <summary>The deploy action's Horde tool id — the editable identity setting (D-STM-2), persisted.</summary>
	public string DeployToolId
	{
		get => _store.Current.DeployToolId;
		set => UpdateStore(settings => settings.DeployToolId = value);
	}

	/// <summary>The pinned deployment id for the deploy tool, or null for latest (persisted; unset is null).</summary>
	public string? DeployToolPinnedDeploymentId
	{
		get => _store.Current.DeployToolPinnedDeploymentId;
		set => UpdateStore(settings => settings.DeployToolPinnedDeploymentId = value);
	}

	// --- Sub-tool cache management (Tools tab), delegated to the single Horde boundary ---

	/// <summary>Lists cached sub-tool versions with their sizes; a disk scan, not a Horde query (REQ-STM-6).</summary>
	public Task<IReadOnlyList<CachedTool>> ListCachedToolsAsync(CancellationToken ct) => RunOwnedAsync(_toolService.ListCachedAsync, ct);

	/// <summary>Reclaims a cached tool version, freeing its disk — atomically, and whatever is using it (D-LC-9).</summary>
	public Task DeleteCachedToolAsync(string toolId, string deploymentId, CancellationToken ct) => RunOwnedAsync(async token =>
	{
		await _toolService.DeleteAsync(toolId, deploymentId, token);
		return true;
	}, ct);

	// Mutate the persisted store in place and write it back.
	void UpdateStore(Action<UnrealOnboardSettings> mutate)
	{
		UnrealOnboardSettings settings = _store.Current;
		mutate(settings);
		_store.UpdateSettings(settings);
	}

	/// <summary>
	/// Aggregates every source's catalog into one list. On identifier collision the first source to declare
	/// it wins, silently (D-A-5); later duplicates are dropped.
	/// </summary>
	public async IAsyncEnumerable<CatalogEntry> GetCatalogAsync([EnumeratorCancellation] CancellationToken ct)
	{
		IReadOnlyList<CatalogEntry> entries = await RunOwnedAsync(async token =>
		{
			List<CatalogEntry> catalog = new List<CatalogEntry>();
			HashSet<string> seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (ITravelPackageSource source in _sources)
			{
				await foreach (CatalogEntry entry in source.ListAsync(token).WithCancellation(token))
				{
					if (seen.Add(entry.Identifier))
					{
						catalog.Add(entry);
					}
				}
			}
			return (IReadOnlyList<CatalogEntry>)catalog;
		}, ct);
		foreach (CatalogEntry entry in entries)
		{
			ct.ThrowIfCancellationRequested();
			yield return entry;
		}
	}

	/// <summary>
	/// Hydrates a card's type-specific detail against the sources — the first source that produces it wins, mirroring
	/// <see cref="ResolveAsync"/>'s first-match routing (D-PCM-7). Null if no source produces it (unknown id, or the
	/// owning source is currently unable to fetch), leaving the card in its generic form (D-A-1b).
	/// </summary>
	public Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct) => RunOwnedAsync(token => HydrateCoreAsync(identifier, token), ct);

	async Task<HydratedCard?> HydrateCoreAsync(string identifier, CancellationToken ct)
	{
		foreach (ITravelPackageSource source in _sources)
		{
			try
			{
				HydratedCard? card = await source.HydrateAsync(identifier, ct);
				if (card != null)
				{
					return card;
				}
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				// Hydration is best-effort enrichment; a source fault leaves the card generic (D-A-1b), logged not surfaced.
				_logger.LogWarning(ex, "Source {Source} failed to hydrate '{Identifier}'.", source.GetType().Name, identifier);
			}
		}
		return null;
	}

	/// <summary>
	/// Fetches a card's hero-art bytes against the sources — the first source that produces them wins, mirroring
	/// <see cref="HydrateAsync"/>'s first-match routing. Null if no source produces them (unowned reference, or the
	/// owning source is currently unable to fetch), leaving the card on its placeholder.
	/// </summary>
	public Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct) => RunOwnedAsync(token => FetchImageCoreAsync(imageRef, token), ct);

	async Task<byte[]?> FetchImageCoreAsync(PackageRef imageRef, CancellationToken ct)
	{
		foreach (ITravelPackageSource source in _sources)
		{
			try
			{
				byte[]? bytes = await source.FetchImageAsync(imageRef, ct);
				if (bytes != null)
				{
					return bytes;
				}
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				// Hero art is best-effort; a source fault leaves the card on its placeholder, logged not surfaced.
				_logger.LogWarning(ex, "Source {Source} failed to fetch image '{Locator}'.", source.GetType().Name, imageRef.Locator);
			}
		}
		return null;
	}

	/// <summary>
	/// Resolves an identifier against the sources — the first source holding it wins (REQ-F-11).
	/// </summary>
	/// <exception cref="PackageNotFoundException">No source holds the identifier.</exception>
	/// <exception cref="PackageResolutionException">
	/// A source holds the identifier but could not produce its package (surfaced at the point of use, D-A-18).
	/// </exception>
	public Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct) => RunOwnedAsync(token => ResolveCoreAsync(identifier, token), ct);

	async Task<TravelPackage> ResolveCoreAsync(string identifier, CancellationToken ct)
	{
		foreach (ITravelPackageSource source in _sources)
		{
			try
			{
				return await source.ResolveAsync(identifier, ct);
			}
			catch (PackageNotFoundException)
			{
				// Try the next source.
			}
		}
		throw new PackageNotFoundException(identifier);
	}

	/// <summary>
	/// Ingests a dropped <c>.json</c> file as a file-backed boarding pass and refreshes the catalog. Routed to
	/// the writable source (the manifest source is read-only); null if none is registered.
	/// </summary>
	public CatalogEntry? IngestFile(string filePath)
	{
		if (_writableSource == null)
		{
			return null;
		}
		CatalogEntry? added = _writableSource.AddDroppedPass(filePath);
		if (added != null)
		{
			Notify(_catalogObservers);
		}
		return added;
	}

	/// <summary>The passes added at runtime (drop / "Add file…"); empty if there is no writable source.</summary>
	public IReadOnlyList<CatalogEntry> AddedFilePasses => _writableSource?.AddedPasses ?? Array.Empty<CatalogEntry>();

	/// <summary>
	/// Forces every source to drop its cached listing and re-read, then raises <see cref="CatalogChanged"/> so the
	/// catalog view reloads (D-A-20). The seam a manual "Refresh" and a source-config change trigger.
	/// </summary>
	public void RefreshCatalog()
	{
		foreach (ITravelPackageSource source in _sources)
		{
			try
			{
				source.Refresh();
			}
			catch (Exception ex)
			{
				// One source's refresh fault must not stop the others refreshing or suppress the reload signal.
				_logger.LogWarning(ex, "Source {Source} failed to refresh.", source.GetType().Name);
			}
		}
		Notify(_catalogObservers);
	}

	/// <summary>Removes a runtime-added pass by identifier and refreshes the catalog.</summary>
	public void RemoveFile(string identifier)
	{
		if (_writableSource == null)
		{
			return;
		}
		_writableSource.RemoveAdded(identifier);
		Notify(_catalogObservers);
	}

	/// <summary>
	/// Removes the runtime-added pass stored under the name of a file if <paramref name="accept"/> accepts its text, and
	/// refreshes the catalog when it does. Returns whether the pass was removed.
	/// </summary>
	public async Task<bool> RemoveFileIfAsync(string fileName, Func<string, CancellationToken, Task<bool>> accept, CancellationToken ct)
	{
		if (_writableSource == null || !await _writableSource.RemoveAddedIfAsync(fileName, accept, ct))
		{
			return false;
		}
		Notify(_catalogObservers);
		return true;
	}

	/// <summary>Commits a confirmed journey and its retained completion before queue advancement.</summary>
	public void Enqueue(Journey journey)
	{
		lock (_gate)
		{
			ThrowIfStopping();
			if (journey.State != JourneyState.Queued || journey.Execution != null)
			{
				throw new InvalidOperationException("Only a queued journey without an execution can be accepted.");
			}
			if (!_completions.TryAdd(journey.Id, new TaskCompletionSource<JourneyResult>(TaskCreationOptions.RunContinuationsAsynchronously)))
			{
				throw new InvalidOperationException("A journey with this ID was already accepted.");
			}
			_journeys.Add(journey);
			Notify(_addedObservers, journey);
			Notify(_stateObservers, journey);
			StartNextIfIdle();
		}
	}

	/// <summary>Cancels accepted work. Cancelling a completion wait alone does not cancel the journey.</summary>
	public void Cancel(string journeyId)
	{
		IJourneyExecution? execution;
		lock (_gate)
		{
			Journey? journey = _journeys.FirstOrDefault(item => string.Equals(item.Id, journeyId, StringComparison.OrdinalIgnoreCase));
			if (journey == null || IsTerminal(journey.State))
			{
				return;
			}
			execution = journey.Execution;
			if (execution == null)
			{
				CompleteQueuedCancellation(journey);
			}
		}
		try
		{
			execution?.Cancel();
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "A cancellation callback failed for journey {JourneyId}.", journeyId);
		}
	}

	public Task<JourneyResult> WaitForCompletionAsync(string journeyId, CancellationToken ct)
	{
		lock (_gate)
		{
			if (!_completions.TryGetValue(journeyId, out TaskCompletionSource<JourneyResult>? completion))
			{
				return Task.FromException<JourneyResult>(new KeyNotFoundException("This runtime did not accept the journey."));
			}
			return completion.Task.WaitAsync(ct);
		}
	}

	public Task<JourneyResult> CancelAsync(string journeyId, CancellationToken ct)
	{
		Cancel(journeyId);
		return WaitForCompletionAsync(journeyId, ct);
	}

	void CompleteQueuedCancellation(Journey journey)
	{
		if (journey.TryTransition(JourneyState.Cancelled))
		{
			journey.ExecutionContext.ClearEphemeral();
			journey.MarkEnded(DateTimeOffset.UtcNow);
			_completions[journey.Id].TrySetResult(new JourneyResult(journey.Id, journey.State, journey.EndedAt,
				Array.Empty<OnboardRequirement>(), JourneyPersistenceStatus.NotAttempted, Array.Empty<JourneyPersistenceFailure>()));
			Notify(_stateObservers, journey);
		}
	}

	void StartNextIfIdle()
	{
		lock (_gate)
		{
			if (_stopping || _currentJourney != null
				|| _journeys.FirstOrDefault(journey => journey.State == JourneyState.Queued) is not Journey next)
			{
				return;
			}
			_currentJourney = next;
			Task run = Task.Run(() => RunGuardedAsync(next));
			_runs.Add(run);
			_ = ObserveRunAsync(run);
		}
	}

	async Task ObserveRunAsync(Task run)
	{
		try
		{
			await run;
		}
		catch (Exception ex)
		{
			_logger.LogError(ex, "An Onboard run failed during finalization.");
		}
		finally
		{
			lock (_gate)
			{
				_runs.Remove(run);
			}
		}
	}

	async Task RunGuardedAsync(Journey journey)
	{
		JourneyExecution? execution = null;
		void OnStateChanged(JourneyState state)
		{
			if (!IsTerminal(state))
			{
				RaiseStateChanged(journey);
			}
		}
		journey.StateChangedInline += OnStateChanged;
		try
		{
			lock (_gate)
			{
				if (_stopping || journey.State != JourneyState.Queued)
				{
					return;
				}
				execution = _newExecution(journey);
			}
			await execution.RunAsync(_runCancellation.Token);
		}
		catch (Exception ex)
		{
			_logger.LogError(ex, "Journey {JourneyId} failed to run.", journey.Id);
			journey.TryTransition(JourneyState.Running);
			journey.TryTransition(JourneyState.Failed);
			if (journey.EndedAt == null)
			{
				journey.MarkEnded(DateTimeOffset.UtcNow);
			}
		}
		finally
		{
			journey.ExecutionContext.ClearEphemeral();
			journey.StateChangedInline -= OnStateChanged;
			RaiseStateChanged(journey);
			JourneyResult result = execution?.Result ?? new JourneyResult(journey.Id, journey.State, journey.EndedAt,
				Array.Empty<OnboardRequirement>(), JourneyPersistenceStatus.NotAttempted, Array.Empty<JourneyPersistenceFailure>());
			lock (_gate)
			{
				_completions[journey.Id].TrySetResult(result);
				if (_currentJourney == journey)
				{
					_currentJourney = null;
				}
			}
			journey.Output.WhenIdleInline(() => Release(journey, result));
			StartNextIfIdle();
		}
	}

	internal Task<T> RunOwnedAsync<T>(Func<CancellationToken, Task<T>> operation, CancellationToken ct)
	{
		if (ct.IsCancellationRequested)
		{
			return Task.FromCanceled<T>(ct);
		}
		lock (_gate)
		{
			if (_stopping)
			{
				return Task.FromException<T>(new ObjectDisposedException(nameof(UnrealOnboardCoordinator)));
			}
			return _work.RunAsync(operation, ct);
		}
	}

	void ThrowIfStopping()
	{
		if (_stopping)
		{
			throw new ObjectDisposedException(nameof(UnrealOnboardCoordinator));
		}
	}

	public Task StopAsync()
	{
		lock (_gate)
		{
			if (_stopTask == null)
			{
				_stopping = true;
				foreach (Journey journey in _journeys.Where(item => item.State == JourneyState.Queued && item.Execution == null))
				{
					CompleteQueuedCancellation(journey);
				}
				Task[] runs = _runs.ToArray();
				Task preparationDrain = _work.StopAsync();
				_stopTask = Task.Run(() => StopCoreAsync(runs, preparationDrain));
			}
			return _stopTask;
		}
	}

	async Task StopCoreAsync(Task[] runs, Task preparationDrain)
	{
		List<Task> drains = new List<Task> { preparationDrain };
		try
		{
			await _runCancellation.CancelAsync();
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "An Onboard run cancellation callback failed during shutdown.");
		}
		drains.AddRange(runs);
		foreach (P4BoardingPassSource source in _sources.OfType<P4BoardingPassSource>().Distinct())
		{
			drains.Add(source.StopAsync());
		}
		if (_workspaceProvider != null)
		{
			drains.Add(_workspaceProvider.StopAsync());
		}
		drains.Add(_toolService.StopAsync());
		try
		{
			await Task.WhenAll(drains);
		}
		finally
		{
			_runCancellation.Dispose();
			lock (_gate)
			{
				_runs.Clear();
			}
			DisposeObservers();
		}
	}

	public ValueTask DisposeAsync() => new ValueTask(StopAsync());

	// Drops the journey from the in-memory set and signals the view, which picks it up from the history as the on-disk
	// summary its terminal transition already recorded. A journey retains the whole of its output for as long as it is
	// held, and every one of them is reconstructible from its folder (LoadPastJourney re-reads the record, the package
	// data, and output.log), so holding a finished journey past its readers only grows the session's memory by output
	// nobody is looking at. Keep a journey when persistence failed so stale or incomplete history cannot replace its
	// terminal state, accepted inputs or remaining output during this runtime session.
	void Release(Journey journey, JourneyResult result)
	{
		lock (_gate)
		{
			if (result.Persistence != JourneyPersistenceStatus.Succeeded || !_history.ContainsKey(journey.Id))
			{
				return;
			}
			_journeys.Remove(journey);
		}
		Notify(_historyObservers);
	}

	// Refreshes the journey's on-disk summary (so history tracks the transition) then raises StateChanged for the view.
	// The summary refresh is a non-critical side-effect: guard it so a read fault never suppresses the state
	// notification or (in Enqueue) the subsequent queue advance.
	void RaiseStateChanged(Journey journey)
	{
		try
		{
			RefreshSummary(journey.Id);
		}
		catch (Exception ex)
		{
			_logger.LogError(ex, "Failed to refresh journey {JourneyId} summary on state change.", journey.Id);
		}
		Notify(_stateObservers, journey);
	}
	void AddObserver(List<StateObserver> observers, Delegate? handler, Action<Journey?> deliver)
	{
		if (handler == null)
		{
			return;
		}
		lock (_gate)
		{
			if (!_stopping)
			{
				observers.Add(new StateObserver(handler, deliver, _logger));
			}
		}
	}

	void RemoveObserver(List<StateObserver> observers, Delegate? handler)
	{
		lock (_gate)
		{
			int index = observers.FindLastIndex(observer => observer.Handler == handler);
			if (index >= 0)
			{
				observers[index].Dispose();
				observers.RemoveAt(index);
			}
		}
	}

	void Notify(List<StateObserver> observers, Journey? journey = null)
	{
		lock (_gate)
		{
			foreach (StateObserver observer in observers)
			{
				observer.Post(journey);
			}
		}
	}

	void DisposeObservers()
	{
		lock (_gate)
		{
			foreach (StateObserver observer in _stateObservers.Concat(_addedObservers).Concat(_catalogObservers).Concat(_historyObservers))
			{
				observer.Dispose();
			}
			_stateObservers.Clear();
			_addedObservers.Clear();
			_catalogObservers.Clear();
			_historyObservers.Clear();
		}
	}

	// A snapshot signal holds one pending value and one delivery worker per observer. Consumers re-read current state.
	sealed class StateObserver : IDisposable
	{
		readonly object _gate = new object();
		readonly Action<Journey?> _deliver;
		readonly ILogger _logger;
		Journey? _latest;
		bool _pending;
		bool _delivering;
		bool _disposed;

		public Delegate Handler { get; }

		public StateObserver(Delegate handler, Action<Journey?> deliver, ILogger logger)
		{
			Handler = handler;
			_deliver = deliver;
			_logger = logger;
		}

		public void Post(Journey? journey)
		{
			lock (_gate)
			{
				if (_disposed)
				{
					return;
				}
				_latest = journey;
				_pending = true;
				if (!_delivering)
				{
					_delivering = true;
					_ = Task.Run(Deliver);
				}
			}
		}

		void Deliver()
		{
			while (true)
			{
				Journey? journey;
				lock (_gate)
				{
					if (_disposed || !_pending)
					{
						_delivering = false;
						return;
					}
					journey = _latest;
					_latest = null;
					_pending = false;
				}
				try
				{
					_deliver(journey);
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "An Onboard coordinator observer failed.");
				}
			}
		}

		public void Dispose()
		{
			lock (_gate)
			{
				_disposed = true;
				_pending = false;
				_latest = null;
			}
		}
	}
}
