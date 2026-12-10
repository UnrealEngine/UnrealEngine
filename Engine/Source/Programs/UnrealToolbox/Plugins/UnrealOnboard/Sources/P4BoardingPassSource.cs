// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.CompilerServices;
using System.Text;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A boarding pass source backed by the Perforce manifests at the configured depot paths
/// (<see cref="UnrealOnboardSettings.P4ManifestPaths"/>). Each committed manifest is a cheap, author-controlled index
/// (D-PCM-1): listing issues one <c>p4 print</c> per configured manifest and yields one generic <see cref="CatalogEntry"/>
/// per package — no per-package ticket fetch. Package-specific card detail is hydrated later (D-PCM-7) and a package's
/// ticket is fetched only at resolve, both by <c>p4 print</c>-ing the ticket and running the existing first-match
/// <see cref="IPackageParser"/> seam (no second parsing mechanism). Perforce is accessed via <c>EpicGames.Perforce</c>
/// directly against the user's ambient P4 environment (D-PF-1) — no plugin-held credentials.
/// <para>
/// Manifests load independently with per-path fault isolation: a failure on one path never empties or fails the others.
/// The aggregated listing is cached for the app session as the <b>last good</b> load until a manual <see cref="Refresh"/>.
/// A per-path (re)load that fails while a prior good load is held for that path retains those entries and reports the
/// path <see cref="CatalogSourceState.Degraded"/> (D-A-1b, REQ-PCM-10) rather than overwriting them with empty; a path
/// that never loaded contributes nothing. A package's ticket is fetched at most once per session and shared by hydrate
/// and resolve — concurrent callers await one <c>p4 print</c>; a failed fetch is retried.
/// </para>
/// </summary>
sealed class P4BoardingPassSource : ITravelPackageSource, IAsyncDisposable
{
	// The source-injected facet whose value is the manifest's top-level label, or the depot path when unlabelled
	// (REQ-PCM-6, D-PCM-4).
	const string CatalogCategory = "Catalog";

	readonly JsonConfig<UnrealOnboardSettings> _settings;
	readonly ManifestLoader _manifestLoader;
	readonly IReadOnlyList<IPackageParser> _parsers;
	readonly ILogger<P4BoardingPassSource> _logger;
	readonly Func<string, CancellationToken, Task<string?>> _printAsync;
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2213", Justification = "DisposeAsync delegates to StopAsync, which drains and disposes this owned lifetime.")]
	readonly OnboardWorkLifetime _work;
	readonly object _statusGate = new object();
	readonly List<StatusObserver> _statusObservers = new List<StatusObserver>();
	Task? _stopTask;

	readonly object _cacheLock = new object();
	// The session-frozen aggregate of every path's contributed entries; null forces a (re)load on the next list.
	List<CatalogEntry>? _aggregate;
	// The in-flight reload shared by concurrent cold-cache callers (single-flight): a slower stale load cannot
	// overwrite a newer one, and callers await one load rather than racing duplicate p4 prints.
	Task<LoadResult>? _loadInFlight;
	// Bumped on every invalidation (Refresh / config change). Loads, tickets, and hydrated cards enter their caches only
	// while their generation is current, so work started before an edit cannot overwrite the post-edit state.
	int _generation;
	// The last successful load per depot path, retained so a failed reload of that path degrades instead of emptying.
	readonly Dictionary<string, LoadedManifest> _lastGoodByPath = new Dictionary<string, LoadedManifest>(StringComparer.OrdinalIgnoreCase);
	IReadOnlyList<CatalogSourceStatus> _statuses = Array.Empty<CatalogSourceStatus>();

	readonly object _hydrationLock = new object();
	readonly Dictionary<string, HydratedCard> _hydrated = new Dictionary<string, HydratedCard>(StringComparer.OrdinalIgnoreCase);

	// Per-identifier ticket fetch shared by hydrate and resolve: an in-flight fetch is awaited by later callers (one
	// p4 print per id), a successful fetch is retained for the session, and a failed/faulted one is discarded so a
	// later caller retries.
	readonly object _ticketLock = new object();
	readonly Dictionary<string, Task<string?>> _tickets = new Dictionary<string, Task<string?>>(StringComparer.OrdinalIgnoreCase);

	// Per-locator hero-image fetch shared by concurrent callers: an in-flight fetch is awaited by later callers (one
	// p4 print per locator), a successful fetch is retained for the session, and a failed/faulted one is discarded so
	// a later caller retries. Cleared on Refresh.
	readonly object _imageLock = new object();
	readonly Dictionary<string, Task<byte[]?>> _images = new Dictionary<string, Task<byte[]?>>(StringComparer.OrdinalIgnoreCase);

	public P4BoardingPassSource(JsonConfig<UnrealOnboardSettings> settings, ManifestLoader manifestLoader, IEnumerable<IPackageParser> parsers, ILogger<P4BoardingPassSource> logger, Func<string, CancellationToken, Task<string?>>? printAsync = null)
	{
		_settings = settings;
		_manifestLoader = manifestLoader;
		_parsers = [.. parsers];
		_logger = logger;
		_printAsync = printAsync ?? PrintAsync;
		_work = new OnboardWorkLifetime(logger);
	}

	/// <summary>
	/// The per-path load status the settings UI binds to (REQ-PCM-9): one entry per configured manifest, with its
	/// state and the optional top-level label captured from the last successful load. Empty until the first list.
	/// </summary>
	public IReadOnlyList<CatalogSourceStatus> SourceStatuses
	{
		get
		{
			lock (_cacheLock)
			{
				return _statuses;
			}
		}
	}

	/// <summary>Raised after a load pass updates <see cref="SourceStatuses"/>, so the settings section can rebuild its
	/// per-path rows once the load actually finishes (not merely when a reload is requested). May be raised off-thread.</summary>
	public event Action? StatusChanged
	{
		add
		{
			if (value != null)
			{
				lock (_statusGate)
				{
					if (_stopTask == null)
					{
						_statusObservers.Add(new StatusObserver(value, _logger));
					}
				}
			}
		}
		remove
		{
			lock (_statusGate)
			{
				int index = _statusObservers.FindLastIndex(observer => observer.Handler == value);
				if (index >= 0)
				{
					_statusObservers[index].Dispose();
					_statusObservers.RemoveAt(index);
				}
			}
		}
	}

	/// <summary>
	/// True while any configured path is serving a prior good load after a failed reload — entries stay visible but
	/// that path's catalog is stale until Perforce recovers (D-A-1b).
	/// </summary>
	public bool IsDegraded
	{
		get
		{
			lock (_cacheLock)
			{
				return _statuses.Any(s => s.State == CatalogSourceState.Degraded);
			}
		}
	}

	/// <summary>
	/// A snapshot of the configured manifest depot paths (<see cref="UnrealOnboardSettings.P4ManifestPaths"/>) the
	/// settings section binds to. Empty when unset.
	/// </summary>
	public IReadOnlyList<string> ConfiguredPaths
	{
		get
		{
			lock (_cacheLock)
			{
				return _settings.Current.P4ManifestPaths.ToList();
			}
		}
	}

	/// <summary>
	/// Appends a manifest depot path to the persisted config, returning whether it was added. Null/whitespace and
	/// case-insensitive duplicates are ignored (false). Does not reload — the caller triggers a refresh.
	/// </summary>
	public bool AddManifestPath(string path)
	{
		if (string.IsNullOrWhiteSpace(path))
		{
			return false;
		}
		string trimmed = path.Trim();
		UnrealOnboardSettings settings = _settings.Current;
		lock (_cacheLock)
		{
			if (settings.P4ManifestPaths.Any(p => string.Equals(p, trimmed, StringComparison.OrdinalIgnoreCase)))
			{
				return false;
			}
			// Swap in a new list rather than mutate in place, so a concurrent load enumerating the prior list is unaffected.
			settings.P4ManifestPaths = new List<string>(settings.P4ManifestPaths) { trimmed };
		}
		_settings.UpdateSettings(settings);
		return true;
	}

	/// <summary>
	/// Removes a manifest depot path (case-insensitive) from the persisted config, returning whether one was removed.
	/// Does not reload — the caller triggers a refresh.
	/// </summary>
	public bool RemoveManifestPath(string path)
	{
		UnrealOnboardSettings settings = _settings.Current;
		lock (_cacheLock)
		{
			List<string> remaining = settings.P4ManifestPaths
				.Where(p => !string.Equals(p, path, StringComparison.OrdinalIgnoreCase))
				.ToList();
			if (remaining.Count == settings.P4ManifestPaths.Count)
			{
				return false;
			}
			settings.P4ManifestPaths = remaining;
		}
		_settings.UpdateSettings(settings);
		return true;
	}

	/// <summary>
	/// Drops the session-frozen listing so the next list reloads every configured manifest, and clears the ticket and
	/// hydrated-card caches so a refresh re-fetches them (D-A-20). The last-good entries per path are retained so a
	/// failed reload still degrades rather than empties. Bumps the generation so a load already running with the prior
	/// config discards its result instead of overwriting the reload this triggers.
	/// </summary>
	public void Refresh()
	{
		lock (_cacheLock)
		{
			_aggregate = null;
			_loadInFlight = null;
			_generation++;
		}
		lock (_ticketLock)
		{
			_tickets.Clear();
		}
		lock (_hydrationLock)
		{
			_hydrated.Clear();
		}
		lock (_imageLock)
		{
			_images.Clear();
		}
	}

	public async IAsyncEnumerable<CatalogEntry> ListAsync([EnumeratorCancellation] CancellationToken ct)
	{
		IReadOnlyList<CatalogEntry> entries = await GetEntriesAsync(ct);
		foreach (CatalogEntry entry in entries)
		{
			ct.ThrowIfCancellationRequested();
			yield return entry;
		}
	}

	public async Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct)
	{
		lock (_hydrationLock)
		{
			if (_hydrated.TryGetValue(identifier, out HydratedCard? cached))
			{
				return cached;
			}
		}

		CatalogEntry? entry = FindLoaded(identifier, out int generation);
		if (entry == null)
		{
			// Not one of this source's listed entries (or nothing has loaded) — the aggregator tries the next source.
			return null;
		}

		HydratedCard? card = await FetchCardAsync(entry, generation, ct);
		if (card != null)
		{
			// Cache only a completed hydration, so re-displaying a card issues no new p4 print; a fetch that failed or
			// was cancelled leaves the id uncached and retryable (the card stays generic meanwhile, D-A-1b).
			lock (_cacheLock)
			{
				if (generation == _generation)
				{
					lock (_hydrationLock)
					{
						_hydrated[identifier] = card;
					}
				}
			}
		}
		return card;
	}

	public async Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct)
	{
		if (imageRef.Scheme != "perforce")
		{
			// A reference this source does not own — the aggregator tries the next source.
			return null;
		}
		return await GetImageAsync(imageRef.Locator).WaitAsync(ct);
	}

	public async Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct)
	{
		int generation;
		lock (_cacheLock)
		{
			generation = _generation;
		}
		IReadOnlyList<CatalogEntry> entries = await GetEntriesAsync(ct);
		CatalogEntry? entry = entries.FirstOrDefault(e => string.Equals(e.Identifier, identifier, StringComparison.OrdinalIgnoreCase));
		if (entry == null)
		{
			// Not held here — route to the next source (a genuinely unknown id ends as "not found" at the aggregate).
			throw new PackageNotFoundException(identifier);
		}

		string? ticket = await GetTicketAsync(entry.Identifier, entry.Ref.Locator, generation).WaitAsync(ct);
		if (ticket == null)
		{
			// Ticket unfetchable: depot path missing, no permission, or Perforce unavailable / not logged in. Typed so
			// it surfaces at the point of use and fails the journey step (D-A-18), never a silent no-op.
			throw new PackageResolutionException(identifier,
				$"Could not fetch the boarding pass for '{identifier}' from Perforce. Check that you are signed in to Perforce and that the depot path '{entry.Ref.Locator}' exists.");
		}

		foreach (IPackageParser parser in _parsers)
		{
			if (parser.TryParsePackage(identifier, ticket) is TravelPackage package)
			{
				return package;
			}
		}
		throw new PackageResolutionException(identifier, $"The boarding pass for '{identifier}' is in an unrecognized format.");
	}

	/// <summary>
	/// The package at a depot path, fetched by the same <c>p4 print</c> a ticket fetch uses and parsed with the depot path
	/// as its identifier. Reads through no cache and adds nothing to the catalog.
	/// </summary>
	/// <exception cref="PackageResolutionException">
	/// The ticket could not be fetched (unreachable, not signed in, missing path, no permission) or no parser recognizes it.
	/// </exception>
	public async Task<TravelPackage> ResolveDepotPathAsync(string depotPath, CancellationToken ct)
	{
		string? ticket = await _work.RunAsync(token => _printAsync(depotPath, token), ct);
		if (ticket == null)
		{
			throw new PackageResolutionException(depotPath,
				$"Could not fetch the boarding pass from Perforce. Check that you are signed in to Perforce and that the depot path '{depotPath}' exists.");
		}
		foreach (IPackageParser parser in _parsers)
		{
			if (parser.TryParsePackage(depotPath, ticket) is TravelPackage package)
			{
				return package;
			}
		}
		throw new PackageResolutionException(depotPath, $"The file at '{depotPath}' is not a recognized boarding pass.");
	}

	/// <summary>
	/// Whether <paramref name="text"/> is a revision of the file at a depot path, as the <c>p4 print</c> that
	/// <see cref="ResolveDepotPathAsync"/> uses returns it. Prints revisions from the first until one matches or a print
	/// fails. A print fails past the head revision, at a deleted revision, and when Perforce is unreachable, so a revision
	/// after a deleted one is never compared.
	/// </summary>
	public async Task<bool> IsDepotRevisionAsync(string depotPath, string text, CancellationToken ct)
	{
		for (int revision = 1; ; revision++)
		{
			string fileSpec = $"{depotPath}#{revision}";
			string? printed = await _work.RunAsync(token => _printAsync(fileSpec, token), ct);
			if (printed == null)
			{
				return false;
			}
			if (printed == text)
			{
				return true;
			}
		}
	}

	CatalogEntry? FindLoaded(string identifier, out int generation)
	{
		lock (_cacheLock)
		{
			generation = _generation;
			return _aggregate?.FirstOrDefault(e => string.Equals(e.Identifier, identifier, StringComparison.OrdinalIgnoreCase));
		}
	}

	async Task<IReadOnlyList<CatalogEntry>> GetEntriesAsync(CancellationToken ct)
	{
		Task<LoadResult> load;
		lock (_cacheLock)
		{
			// A successful load is frozen for the session until Refresh (D-A-20). Concurrent cold-cache callers share one
			// in-flight reload, so a slower stale load cannot overwrite a newer one.
			if (_aggregate != null)
			{
				return _aggregate;
			}
			load = _loadInFlight ??= StartLoadAsync();
		}
		// Await with the caller's token so a cancelled caller stops waiting without aborting the shared load.
		LoadResult result = await load.WaitAsync(ct);
		return result.Aggregate;
	}

	// Snapshots the configured paths (deduplicated) and the retained last-good loads under the lock the caller holds,
	// then runs the reload detached from any single caller.
	Task<LoadResult> StartLoadAsync()
	{
		int generation = _generation;
		List<string> paths = _settings.Current.P4ManifestPaths
			.Where(p => !string.IsNullOrWhiteSpace(p))
			.Distinct(StringComparer.OrdinalIgnoreCase)
			.ToList();
		Dictionary<string, LoadedManifest> priorGood = new Dictionary<string, LoadedManifest>(_lastGoodByPath, StringComparer.OrdinalIgnoreCase);
		return _work.RunAsync(token => RunLoadAsync(paths, priorGood, generation, token), CancellationToken.None);
	}

	async Task<LoadResult> RunLoadAsync(List<string> paths, Dictionary<string, LoadedManifest> priorGood, int generation, CancellationToken ct)
	{
		bool applied = false;
		try
		{
			// Fetch + parse off the calling thread so listing never blocks the UI on Perforce (REQ-PCM-NF-5); detached
			// from any caller's token so one caller's cancellation does not abort the shared load.
			LoadResult result = await LoadAllAsync(paths, priorGood, ct);
			lock (_cacheLock)
			{
				// Write back only if no invalidation happened since this load started; a stale load's result is discarded.
				if (generation == _generation)
				{
					_lastGoodByPath.Clear();
					foreach (KeyValuePair<string, LoadedManifest> pair in result.LastGood)
					{
						_lastGoodByPath[pair.Key] = pair.Value;
					}
					_statuses = result.Statuses;
					_aggregate = result.Aggregate;
					_loadInFlight = null;
					applied = true;
				}
			}
			if (applied)
			{
				RaiseStatusChanged();
			}
			return result;
		}
		finally
		{
			// On a stale-generation or faulted load, free the in-flight slot for this generation only, leaving a
			// superseding load (which set its own _loadInFlight) intact.
			lock (_cacheLock)
			{
				if (!applied && generation == _generation)
				{
					_loadInFlight = null;
				}
			}
		}
	}

	// Loads every configured path independently and aggregates the contributed entries. Per-path fault isolation: a
	// path's fetch/parse failure degrades (retaining its prior good load) or is empty on its own, never affecting others.
	async Task<LoadResult> LoadAllAsync(IReadOnlyList<string> paths, IReadOnlyDictionary<string, LoadedManifest> priorGood, CancellationToken ct)
	{
		List<CatalogEntry> aggregate = new List<CatalogEntry>();
		List<CatalogSourceStatus> statuses = new List<CatalogSourceStatus>(paths.Count);
		Dictionary<string, LoadedManifest> newGood = new Dictionary<string, LoadedManifest>(StringComparer.OrdinalIgnoreCase);
		// Identifiers already contributed by an earlier manifest — a later manifest's duplicate is shadowed (first wins,
		// D-A-5) and logged, mirroring the intra-manifest dedup in ManifestLoader.
		HashSet<string> seenIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

		foreach (string path in paths)
		{
			ct.ThrowIfCancellationRequested();
			LoadedManifest? loaded = await LoadOneAsync(path, ct);
			if (loaded != null)
			{
				newGood[path] = loaded;
				AddEntries(aggregate, seenIds, loaded.Entries, path);
				CatalogSourceState state = loaded.Entries.Count > 0 ? CatalogSourceState.Loaded : CatalogSourceState.Empty;
				statuses.Add(new CatalogSourceStatus(path, state, loaded.Label));
			}
			else if (priorGood.TryGetValue(path, out LoadedManifest? retained))
			{
				// Reload failed but a prior good load is held: keep those entries and mark the path degraded (D-A-1b).
				newGood[path] = retained;
				AddEntries(aggregate, seenIds, retained.Entries, path);
				statuses.Add(new CatalogSourceStatus(path, CatalogSourceState.Degraded, retained.Label));
			}
			else
			{
				// Never loaded / unreachable / unparseable: contribute nothing. The cause was already logged by the
				// fetch/parse path (REQ-PCM-10).
				statuses.Add(new CatalogSourceStatus(path, CatalogSourceState.Failed, Label: null));
			}
		}
		return new LoadResult(aggregate, statuses, newGood);
	}

	// Appends a manifest's entries to the aggregate, dropping an identifier an earlier manifest already contributed
	// (first-source-wins, D-A-5) and logging the shadowed duplicate.
	void AddEntries(List<CatalogEntry> aggregate, HashSet<string> seenIds, IReadOnlyList<CatalogEntry> entries, string path)
	{
		foreach (CatalogEntry entry in entries)
		{
			if (seenIds.Add(entry.Identifier))
			{
				aggregate.Add(entry);
			}
			else
			{
				_logger.LogWarning("Package '{Id}' in manifest '{Path}' is shadowed by an earlier manifest; skipping the duplicate.", entry.Identifier, path);
			}
		}
	}

	// Loads one manifest path into generic entries and captures its top-level label. Null on a fetch failure (transport
	// down / not signed in / missing path) or a parse failure (unparseable / non-object root) — both mapped to the
	// path's degraded-or-failed outcome by the caller; never throws into the aggregate.
	async Task<LoadedManifest?> LoadOneAsync(string manifestPath, CancellationToken ct)
	{
		string? manifestText = await _printAsync(manifestPath, ct);
		if (manifestText == null)
		{
			return null;
		}

		ManifestLoadResult result = _manifestLoader.Load(manifestText);
		if (result.Manifest is not CatalogManifest manifest)
		{
			return null;
		}
		return new LoadedManifest(BuildEntries(manifest, manifestPath), manifest.Label);
	}

	// One generic entry per package: generic display metadata from the entry, the source-injected Catalog facet (the
	// manifest label, or the depot path when unlabelled), the entry's source as the PackageRef, and the optional hero
	// art as an image ref. Presentation/Detail are null — the card paints generic and hydrates later.
	List<CatalogEntry> BuildEntries(CatalogManifest manifest, string manifestPath)
	{
		string catalogValue = string.IsNullOrWhiteSpace(manifest.Label) ? manifestPath : manifest.Label;
		Facet catalogFacet = new Facet(CatalogCategory, catalogValue);
		List<CatalogEntry> entries = new List<CatalogEntry>(manifest.Packages.Count);
		foreach (PackageEntry package in manifest.Packages)
		{
			if (package.Source is not PerforcePackageSource perforce)
			{
				// Only the perforce variant is fetchable this phase; other kinds are indexed but not listed yet.
				_logger.LogWarning("Skipping package '{Id}': unsupported source type this phase.", package.Id);
				continue;
			}
			entries.Add(new CatalogEntry(
				package.Id,
				package.Label,
				new PackageRef("perforce", perforce.Path),
				new List<Facet> { catalogFacet },
				package.Description ?? "",
				package.Featured,
				Presentation: null,
				Detail: null,
				Image: string.IsNullOrWhiteSpace(package.Image) ? null : new PackageRef("perforce", package.Image)));
		}
		return entries;
	}

	// Fetches an entry's ticket and parses it into the type-specific card detail (shared by hydrate; resolve parses the
	// same ticket into a package). Null on a Perforce failure or a payload no parser recognizes — the card stays generic.
	async Task<HydratedCard?> FetchCardAsync(CatalogEntry entry, int generation, CancellationToken ct)
	{
		string? ticket = await GetTicketAsync(entry.Identifier, entry.Ref.Locator, generation).WaitAsync(ct);
		if (ticket == null)
		{
			return null;
		}
		foreach (IPackageParser parser in _parsers)
		{
			if (parser.TryParseEntry(entry.Identifier, entry.Ref, ticket) is CatalogEntry parsed)
			{
				return new HydratedCard(parsed.Presentation, parsed.Detail);
			}
		}
		return null;
	}

	// The shared ticket-text fetch for an identifier: an in-flight fetch is reused (concurrent callers issue one
	// p4 print) and a completed successful fetch is served from cache; a failed/faulted fetch is discarded so a later
	// caller retries. The fetch is detached from any caller's token — a caller that cancels (e.g. a card scrolled off)
	// stops awaiting via WaitAsync without cancelling the fetch other callers share.
	Task<string?> GetTicketAsync(string identifier, string depotPath, int generation)
	{
		lock (_cacheLock)
		{
			if (generation != _generation)
			{
				return _work.RunAsync(token => _printAsync(depotPath, token), CancellationToken.None);
			}
			lock (_ticketLock)
			{
#pragma warning disable CA1849 // IsCompletedSuccessfully proves Result cannot block while this cache lock is held.
				if (_tickets.TryGetValue(identifier, out Task<string?>? existing)
					&& (!existing.IsCompleted || (existing.IsCompletedSuccessfully && existing.Result != null)))
				{
					return existing;
				}
#pragma warning restore CA1849
				Task<string?> fetch = _work.RunAsync(token => _printAsync(depotPath, token), CancellationToken.None);
				if (generation == _generation)
				{
					_tickets[identifier] = fetch;
				}
				return fetch;
			}
		}
	}

	// The shared hero-image fetch for a locator: an in-flight fetch is reused (concurrent callers issue one p4 print)
	// and a completed successful fetch is served from cache; a failed/faulted fetch is discarded so a later caller
	// retries. Detached from any caller's token — a caller that cancels (a card scrolled off) stops awaiting via
	// WaitAsync without cancelling the fetch other callers share.
	Task<byte[]?> GetImageAsync(string locator)
	{
		lock (_imageLock)
		{
#pragma warning disable CA1849 // IsCompletedSuccessfully proves Result cannot block while this cache lock is held.
			if (_images.TryGetValue(locator, out Task<byte[]?>? existing)
				&& (!existing.IsCompleted || (existing.IsCompletedSuccessfully && existing.Result != null)))
			{
				return existing;
			}
#pragma warning restore CA1849
			Task<byte[]?> fetch = _work.RunAsync(token => PrintBytesAsync(locator, token), CancellationToken.None);
			_images[locator] = fetch;
			return fetch;
		}
	}

	// A single p4 print of the depot object's raw bytes (binary art); null on any Perforce failure (unreachable, not
	// signed in, missing path, no permission). Never throws except on cancellation. Unlike PrintAsync the bytes are
	// returned verbatim — no BOM strip, no text decode.
	async Task<byte[]?> PrintBytesAsync(string depotPath, CancellationToken ct)
	{
		try
		{
			ct.ThrowIfCancellationRequested();
			using IPerforceConnection connection = await PerforceConnection.CreateAsync(_logger);
			ct.ThrowIfCancellationRequested();
			PerforceResponse<PrintRecord<byte[]>> response = await connection.TryPrintDataAsync(depotPath, ct);
			if (!response.Succeeded || response.Data.Contents == null)
			{
				_logger.LogWarning("Could not print '{Path}': {Error}", depotPath, response.Error);
				return null;
			}
			return response.Data.Contents;
		}
		catch (Exception ex) when (ex is not OperationCanceledException)
		{
			_logger.LogInformation(ex, "Perforce is unavailable; '{Path}' could not be fetched.", depotPath);
			return null;
		}
	}

	// A single p4 print of the depot object's text; null on any Perforce failure (unreachable, not signed in, missing
	// path, no permission). Never throws except on cancellation.
	async Task<string?> PrintAsync(string depotPath, CancellationToken ct)
	{
		try
		{
			ct.ThrowIfCancellationRequested();
			using IPerforceConnection connection = await PerforceConnection.CreateAsync(_logger);
			ct.ThrowIfCancellationRequested();
			PerforceResponse<PrintRecord<byte[]>> response = await connection.TryPrintDataAsync(depotPath, ct);
			if (!response.Succeeded || response.Data.Contents == null)
			{
				_logger.LogWarning("Could not print '{Path}': {Error}", depotPath, response.Error);
				return null;
			}
			byte[] contents = response.Data.Contents;
			// Skip a leading UTF-8 BOM (EF BB BF): p4 print returns bytes verbatim, and a BOM makes JsonDocument.Parse throw.
			int start = contents.Length >= 3 && contents[0] == 0xEF && contents[1] == 0xBB && contents[2] == 0xBF ? 3 : 0;
			return Encoding.UTF8.GetString(contents, start, contents.Length - start);
		}
		catch (Exception ex) when (ex is not OperationCanceledException)
		{
			_logger.LogInformation(ex, "Perforce is unavailable; '{Path}' could not be fetched.", depotPath);
			return null;
		}
	}

	public Task StopAsync()
	{
		lock (_statusGate)
		{
			return _stopTask ??= StopCoreAsync(_work.StopAsync());
		}
	}

	async Task StopCoreAsync(Task drain)
	{
		await drain.ConfigureAwait(false);
		lock (_statusGate)
		{
			foreach (StatusObserver observer in _statusObservers)
			{
				observer.Dispose();
			}
			_statusObservers.Clear();
		}
	}

	public ValueTask DisposeAsync() => new ValueTask(StopAsync());

	void RaiseStatusChanged()
	{
		lock (_statusGate)
		{
			foreach (StatusObserver observer in _statusObservers)
			{
				observer.Post();
			}
		}
	}

	sealed class StatusObserver : IDisposable
	{
		readonly object _gate = new object();
		readonly ILogger _logger;
		bool _pending;
		bool _delivering;
		bool _disposed;

		public Action Handler { get; }

		public StatusObserver(Action handler, ILogger logger)
		{
			Handler = handler;
			_logger = logger;
		}

		public void Post()
		{
			lock (_gate)
			{
				if (_disposed)
				{
					return;
				}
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
				lock (_gate)
				{
					if (_disposed || !_pending)
					{
						_delivering = false;
						return;
					}
					_pending = false;
				}
				try
				{
					Handler();
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "An Onboard source status observer failed.");
				}
			}
		}

		public void Dispose()
		{
			lock (_gate)
			{
				_disposed = true;
				_pending = false;
			}
		}
	}

	// One manifest's successful load: its generic entries plus the optional top-level label captured for the status
	// surface (null when the manifest is unlabelled; the settings UI falls back to the depot path).
	sealed record LoadedManifest(List<CatalogEntry> Entries, string? Label);

	// The aggregated result of loading every configured path: the combined entries, per-path status, and the retained
	// last-good load per path (carried forward so a later failed reload degrades).
	sealed record LoadResult(List<CatalogEntry> Aggregate, IReadOnlyList<CatalogSourceStatus> Statuses, Dictionary<string, LoadedManifest> LastGood);
}
