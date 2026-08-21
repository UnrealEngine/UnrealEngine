// Copyright Epic Games, Inc. All Rights Reserved.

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
sealed class UnrealOnboardCoordinator : IUnrealOnboardCoordinator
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
	readonly IToolboxPluginHost _host;
	readonly ILogger<UnrealOnboardCoordinator> _logger;

	readonly object _gate = new object();
	readonly List<Journey> _journeys = new List<Journey>();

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
		IToolboxPluginHost host,
		ILogger<UnrealOnboardCoordinator> logger)
	{
		_sources = [.. sources];
		_parsers = [.. parsers];
		_writableSource = _sources.OfType<IMutableTravelPackageSource>().FirstOrDefault();
		_newExecution = newExecution;
		_appDirectories = appDirectories;
		_historyStore = historyStore;
		_store = store;
		_toolService = toolService;
		_host = host;
		_logger = logger;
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

	/// <summary>Raised when a journey's state changes; carries that journey so the view refreshes only it.</summary>
	public event Action<Journey>? StateChanged;

	/// <summary>Raised when the catalog changes (e.g. a file was ingested), so the catalog view reloads.</summary>
	public event Action? CatalogChanged;

	/// <summary>Raised when a journey is added to the set, so a late-bound view can track it from the start.</summary>
	public event Action<Journey>? JourneyAdded;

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
	public event Action? HistoryChanged;

	/// <summary>
	/// Rescans the on-disk journey history (off the UI thread via <see cref="JourneyHistoryStore.ScanAsync"/>), rebuilds
	/// the summary set, and raises <see cref="HistoryChanged"/>. Liveness is evaluated per record during the scan, so a
	/// persisted <see cref="JourneyState.Running"/> record with no live process reads <see cref="JourneyState.Failed"/>
	/// (D-A-27). Overlapping calls coalesce to one in-flight pass.
	/// </summary>
	public Task RefreshHistoryAsync(CancellationToken ct)
	{
		lock (_gate)
		{
			if (_rescan == null)
			{
				Dictionary<string, JourneySummary> historyAtStart = new Dictionary<string, JourneySummary>(_history, StringComparer.OrdinalIgnoreCase);
				_rescan = RunRescanAsync(historyAtStart, ct);
			}
			return _rescan;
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
		HistoryChanged?.Invoke();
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
		if (summary == null)
		{
			return;
		}
		lock (_gate)
		{
			_history[summary.Id] = summary;
		}
		HistoryChanged?.Invoke();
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
	/// data is missing/corrupt/unrecognized, so the caller surfaces a clear error. The boarding-pass ticket is never read.
	/// </summary>
	public Journey? LoadPastJourney(string journeyId)
	{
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
				return Journey.FromRecord(record, package, Array.Empty<ResolvedLeg>(), JourneyOutputReader.Read(journeyDir));
			}
		}
		return null;
	}

	/// <summary>
	/// Reveals the journey's on-disk data folder in the OS file manager. No-op until the folder exists (it is
	/// created when the journey starts running), so a still-queued journey opens nothing.
	/// </summary>
	public void OpenJourneyLogLocation(string journeyId)
	{
		try
		{
			RevealInFileManager(JourneyPaths.JourneyDir(_appDirectories, journeyId));
		}
		catch (Exception ex)
		{
			_logger.LogError(ex, "Failed to open the journey folder for {JourneyId}.", journeyId);
		}
	}

	public void OpenJourneysRootLocation()
	{
		try
		{
			DirectoryReference root = JourneyPaths.JourneysRoot(_appDirectories);
			// Created over hiding the affordance when absent: with no journey ever run the root does not exist, and a reveal
			// of a missing path is a no-op — creating it keeps the button live and shows the user where journeys will land.
			DirectoryReference.CreateDirectory(root);
			RevealInFileManager(root);
		}
		catch (Exception ex)
		{
			_logger.LogError(ex, "Failed to open the journeys folder.");
		}
	}

	// Reveals the folder via the host's OS file-browser capability. No-op until the folder exists (a still-queued
	// journey has no folder yet), so the host is never handed a missing path. A launch fault degrades to a logged
	// no-op — opening the folder is a recoverable UI convenience, not a failure the button command should surface.
	void RevealInFileManager(DirectoryReference directory)
	{
		if (!Directory.Exists(directory.FullName))
		{
			return;
		}
		try
		{
			_host.RevealInFileBrowser(directory.FullName);
		}
		catch (Exception ex)
		{
			_logger.LogError(ex, "Failed to reveal journey folder in the file browser: {Directory}", directory.FullName);
		}
	}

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
	public Task<IReadOnlyList<CachedTool>> ListCachedToolsAsync(CancellationToken ct) => _toolService.ListCachedAsync(ct);

	/// <summary>Reclaims a cached tool version, freeing its disk — atomically, and whatever is using it (D-LC-9).</summary>
	public Task DeleteCachedToolAsync(string toolId, string deploymentId, CancellationToken ct) => _toolService.DeleteAsync(toolId, deploymentId, ct);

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
		HashSet<string> seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
		foreach (ITravelPackageSource source in _sources)
		{
			await foreach (CatalogEntry entry in source.ListAsync(ct).WithCancellation(ct))
			{
				if (seen.Add(entry.Identifier))
				{
					yield return entry;
				}
			}
		}
	}

	/// <summary>
	/// Hydrates a card's type-specific detail against the sources — the first source that produces it wins, mirroring
	/// <see cref="ResolveAsync"/>'s first-match routing (D-PCM-7). Null if no source produces it (unknown id, or the
	/// owning source is currently unable to fetch), leaving the card in its generic form (D-A-1b).
	/// </summary>
	public async Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct)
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
	public async Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct)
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
	public async Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct)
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
			CatalogChanged?.Invoke();
		}
		return added;
	}

	/// <summary>
	/// Ingests already-fetched boarding-pass content as a file-backed boarding pass and refreshes the catalog — the same
	/// ingest a dropped file takes, for a pass whose bytes came from elsewhere (a <c>p4 print</c> of a depot path). The
	/// identifier is derived from <paramref name="suggestedName"/>. Null if the content is unrecognized or no writable
	/// source is registered.
	/// </summary>
	public CatalogEntry? IngestContent(string suggestedName, string rawJson)
	{
		if (_writableSource == null)
		{
			return null;
		}
		CatalogEntry? added = _writableSource.AddPassFromContent(suggestedName, rawJson);
		if (added != null)
		{
			CatalogChanged?.Invoke();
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
		CatalogChanged?.Invoke();
	}

	/// <summary>Removes a runtime-added pass by identifier and refreshes the catalog.</summary>
	public void RemoveFile(string identifier)
	{
		if (_writableSource == null)
		{
			return;
		}
		_writableSource.RemoveAdded(identifier);
		CatalogChanged?.Invoke();
	}

	/// <summary>
	/// Enqueues a confirmed journey; it starts immediately if idle, otherwise runs in confirmation order
	/// (D-A-9). The same boarding pass may be enqueued more than once — no dedup (D-A-19, D-A-26).
	/// </summary>
	public void Enqueue(Journey journey)
	{
		lock (_gate)
		{
			_journeys.Add(journey);
		}
		JourneyAdded?.Invoke(journey);
		RaiseStateChanged(journey);
		StartNextIfIdle();
	}

	/// <summary>
	/// Cancels a journey by id: a queued journey is removed; the running journey is signalled to tear down
	/// and ends <see cref="JourneyState.Cancelled"/> (REQ-F-16, REQ-F-19).
	/// </summary>
	public void Cancel(string journeyId)
	{
		IJourneyExecution? running = null;
		Journey? cancelledQueued = null;
		lock (_gate)
		{
			Journey? journey = _journeys.FirstOrDefault(j => string.Equals(j.Id, journeyId, StringComparison.OrdinalIgnoreCase));
			if (journey == null)
			{
				return;
			}

			// A journey that has been given its run holds the signal that stops it (D-A-10) — captured under the gate,
			// raised outside it. The signal outlives the run, so signalling one already finished changes nothing.
			if (journey.Execution is IJourneyExecution execution)
			{
				running = execution;
			}
			else if (journey.TryTransition(JourneyState.Cancelled))
			{
				// Queued → Cancelled: no execution has been built for it, so it never starts (the transition guard rejects
				// this for a terminal journey).
				_journeys.Remove(journey);
				cancelledQueued = journey;
			}
		}

		running?.Cancel();
		if (cancelledQueued != null)
		{
			RaiseStateChanged(cancelledQueued);
		}
	}

	// Starts the next queued journey when none is running (sequential execution, D-A-19).
	void StartNextIfIdle()
	{
		Journey next;
		JourneyExecution execution;
		lock (_gate)
		{
			// _currentJourney (set here, cleared when the run returns) is the busy flag.
			if (_currentJourney != null)
			{
				return;
			}
			if (_journeys.FirstOrDefault(j => j.State == JourneyState.Queued) is not Journey queued)
			{
				return;
			}
			// Built under the gate: the execution binds itself to the journey as it is constructed, so picking a queued
			// journey and giving it its run are one step — a concurrent Cancel finds either a journey to cancel outright or
			// one with a run to signal, never a journey picked but not yet bound.
			next = queued;
			execution = _newExecution(queued);
			_currentJourney = queued;
		}

		_ = RunGuardedAsync(next, execution);
	}

	// Owns one journey's run start to finish: relays state while it runs, awaits the run (completion is the awaited task,
	// D-A-19), then frees the running slot and advances the queue.
	async Task RunGuardedAsync(Journey journey, JourneyExecution execution)
	{
		// The journey's terminal transition is not relayed here: its record is rewritten after that transition, so a
		// summary refresh from inside it would read the record as it stood before. The terminal signal is raised below,
		// once the run has returned and that write is on disk.
		void OnStateChanged(JourneyState state)
		{
			if (!IsTerminal(state))
			{
				RaiseStateChanged(journey);
			}
		}

		journey.StateChanged += OnStateChanged;
		try
		{
			// No token of the coordinator's own: cancelling a journey is its execution's signal to raise (D-A-10).
			await execution.RunAsync(CancellationToken.None);
		}
		catch (Exception ex)
		{
			_logger.LogError(ex, "Journey {JourneyId} failed to run.", journey.Id);
		}
		finally
		{
			journey.StateChanged -= OnStateChanged;

			// Free the running slot under the gate.
			lock (_gate)
			{
				if (_currentJourney == journey)
				{
					_currentJourney = null;
				}
			}
		}

		RaiseStateChanged(journey);

		// The run is over and its record is on disk, so the journey is needed in memory only for as long as something is
		// still reading it: released here when the run's log writer was the last, or when the last view holding it open goes.
		journey.Output.WhenIdle(() => Release(journey));

		// TODO: post the completion notification (REQ-F-15).

		StartNextIfIdle();
	}

	// Drops the journey from the in-memory set and signals the view, which picks it up from the history as the on-disk
	// summary its terminal transition already recorded. A journey retains the whole of its output for as long as it is
	// held, and every one of them is reconstructible from its folder (LoadPastJourney re-reads the record, the package
	// data, and output.log), so holding a finished journey past its readers only grows the session's memory by output
	// nobody is looking at. A journey whose record never reached disk is kept: releasing it would lose the run from the
	// live set and the history both, leaving nothing to reconstruct it from.
	void Release(Journey journey)
	{
		lock (_gate)
		{
			if (!_history.ContainsKey(journey.Id))
			{
				return;
			}
			_journeys.Remove(journey);
		}
		HistoryChanged?.Invoke();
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
		StateChanged?.Invoke(journey);
	}
}
