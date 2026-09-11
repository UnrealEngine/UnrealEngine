// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Net.Http;
using System.Net.Http.Json;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using UnrealGameSync;

namespace UnrealGameSyncUi
{
	/// <summary>
	/// Keeps the build list in memory and refreshes it on a timer, the way PerforceMonitor and EventMonitor
	/// do for the WinForms client. Requests read whatever snapshot is current and return immediately, so the
	/// page can refresh in the background instead of clearing the list and waiting on Perforce.
	///
	/// The data arrives in three passes, each publishing a new version as soon as it lands:
	///   1. 'p4 changes' over the sync paths, which carries the author, description and time.
	///   2. 'p4 describe' per change, which only the Type column needs.
	///   3. The Horde UGS metadata endpoint, for CIS badges, votes and current users.
	/// Rows therefore appear as soon as (1) completes rather than waiting on the other two.
	/// </summary>
	sealed class ChangeMonitor : IAsyncDisposable
	{
		/// <summary>
		/// Raw changes to ask for up front. 'p4 changes -m N' with no revision range costs much the same for
		/// any N in this region - 0.06s at 50 against Fortnite/Main, 0.28s at 200 - and most of what comes
		/// back is automated and filtered straight out again, so ask for a generous multiple of a page.
		/// </summary>
		const int InitialMaxChanges = 200;

		/// <summary>
		/// Ceiling on the raw changes held. Stops a stream that is almost nothing but automated submits from
		/// turning a request for more rows into an unbounded crawl.
		/// </summary>
		const int MaxChangesCap = 4000;

		/// <summary>
		/// Rows the client asks for before it has said otherwise.
		/// </summary>
		const int DefaultVisibleCount = 50;

		/// <summary>
		/// Most rows a single request can ask for. The client draws an element per row per column, so a list
		/// this long is already more than is useful to scroll; past here it wants filtering, not extending.
		/// </summary>
		public const int MaxVisibleCount = 1000;

		/// <summary>
		/// How often to look for new submits and refreshed badges. The WinForms client polls Perforce for
		/// changes every 5 minutes but its metadata every 30 seconds; picking up new changes is cheap here
		/// (an incremental 'p4 changes @N,#head' is under 100ms) so both happen on the shorter cadence.
		/// </summary>
		static readonly TimeSpan s_pollInterval = TimeSpan.FromSeconds(30.0);

		/// <summary>
		/// Back off after a failed pass rather than hammering a server that is refusing us.
		/// </summary>
		static readonly TimeSpan s_retryInterval = TimeSpan.FromSeconds(20.0);

		static readonly JsonSerializerOptions s_jsonOptions = new JsonSerializerOptions { PropertyNameCaseInsensitive = true };

		readonly UserWorkspaceSettings _settings;
		readonly ILogger _logger;
		readonly HttpClient _httpClient;

		readonly AsyncEvent _refreshEvent = new AsyncEvent();
		readonly CancellationTokenSource _cancellationSource = new CancellationTokenSource();
		Task? _backgroundTask;
		bool _disposed;

		readonly object _lockObject = new object();

		// Raw changes as Perforce returned them, and the same set ordered newest first for the view. Keyed by
		// number because EnumerateChanges queries each sync path separately, so a change touching more than
		// one comes back more than once.
		readonly Dictionary<int, ChangesRecord> _changesByNumber = new Dictionary<int, ChangesRecord>();
		List<ChangesRecord> _orderedChanges = new List<ChangesRecord>();
		// _orderedChanges with the automated submits taken out: what the build list actually shows. Derived,
		// and rebuilt by RebuildVisibleChanges whenever the changes or the exclude rules move, so the regex
		// pass over every description happens once per update rather than once per reader.
		List<ChangesRecord> _visibleChanges = new List<ChangesRecord>();
		readonly Dictionary<int, PerforceChangeDetails> _details = new Dictionary<int, PerforceChangeDetails>();
		readonly Dictionary<int, ChangeMetadata> _metadata = new Dictionary<int, ChangeMetadata>();

		string[] _excludeChanges = Array.Empty<string>();
		int _maxChanges = InitialMaxChanges;
		// The window the last full query covered. Below _maxChanges means a wider query is owed.
		int _queriedMaxChanges;
		int _desiredVisibleCount = DefaultVisibleCount;
		// Set when a full query came back with fewer changes than it asked for: the sync paths hold nothing
		// older, so asking for more would be wasted.
		bool _reachedOldestChange;
		// Bumped only when something the client can see has actually changed, so an idle poll is free and
		// costs no re-render.
		long _version;
		// A pass is running, and/or one has been asked for and not started yet. Both count as "refreshing" to
		// the client: without the pending half, a refresh requested mid-pass would report idle for the gap
		// between the running pass finishing and the requested one starting.
		bool _refreshInProgress = true;
		bool _refreshPending;
		DateTime? _lastRefreshTime;
		string? _statusMessage;
		string? _errorMessage;
		string? _metadataError;
		string? _stream;

		// The project's UnrealGameSync.ini comes from the depot, so every read is a Perforce round trip plus
		// a print of each config file in the chain. Several endpoints want it; fetch it once and drop it only
		// when a change touching it turns up.
		readonly object _configLock = new object();
		Task<ConfigFile>? _projectConfigTask;

		public ChangeMonitor(UserWorkspaceSettings settings, HttpClient httpClient, ILogger logger)
		{
			_settings = settings;
			_httpClient = httpClient;
			_logger = logger;
		}

		/// <summary>
		/// Stream the workspace is on, as last observed. Null until the first pass has connected.
		/// </summary>
		public string? Stream
		{
			get { lock (_lockObject) { return _stream; } }
		}

		public void Start()
		{
			_backgroundTask ??= Task.Run(() => PollForUpdatesAsync(_cancellationSource.Token));
		}

		/// <summary>
		/// Brings the next poll forward, for when the client knows something may have changed - the window
		/// regaining focus, or a sync finishing.
		/// </summary>
		public void RequestRefresh()
		{
			lock (_lockObject)
			{
				_refreshPending = true;
			}
			_refreshEvent.Set();
		}

		public async ValueTask DisposeAsync()
		{
			// Idempotent: a monitor is disposed when its project is closed, and asking twice should not
			// throw ObjectDisposedException out of the cancellation source.
			if (_disposed)
			{
				return;
			}
			_disposed = true;

			await _cancellationSource.CancelAsync();
			_refreshEvent.Set();
			if (_backgroundTask != null)
			{
				try
				{
					await _backgroundTask;
				}
				catch (OperationCanceledException)
				{
				}
				_backgroundTask = null;
			}
			_cancellationSource.Dispose();
		}

		/// <summary>
		/// Reads the merged UnrealGameSync.ini config for this project: the branch config plus, for a
		/// .uproject, its Build/UnrealGameSync.ini. Cached, so callers should treat it as read-only.
		/// </summary>
		public Task<ConfigFile> GetProjectConfigAsync()
		{
			lock (_configLock)
			{
				// Never hold on to a failed read. RefreshAsync awaits this before anything else, and the only
				// other place the cache is dropped is further into the pass than it would ever reach, so a
				// single transient failure - no VPN yet at startup, an expired login - would otherwise be
				// re-thrown on every poll for the lifetime of the process and the list would never fill in.
				if (_projectConfigTask != null && (_projectConfigTask.IsFaulted || _projectConfigTask.IsCanceled))
				{
					_projectConfigTask = null;
				}

				_projectConfigTask ??= Task.Run(async () =>
				{
					using IPerforceConnection perforce = await ConnectAsync();

					string branchClientPath = $"//{_settings.ClientName}{_settings.BranchPath}";
					DirectoryReference cacheFolder = DirectoryReference.Combine(_settings.RootDir, ".ugs", "cache");

					return await ConfigUtils.ReadProjectConfigFileAsync(
						perforce, branchClientPath, _settings.ClientProjectPath, _settings.ClientProjectPath, cacheFolder,
						new List<KeyValuePair<FileReference, DateTime>>(), _logger, CancellationToken.None);
				});
				return _projectConfigTask;
			}
		}

		/// <summary>
		/// The current build list, without touching Perforce. <paramref name="count"/> is how many visible
		/// rows the client wants; asking for more than are held schedules a wider query for the next pass.
		/// When <paramref name="knownVersion"/> matches what is current, the rows are left out of the result
		/// so an idle poll transfers nothing.
		/// </summary>
		public ChangeSnapshot GetSnapshot(int count, long? knownVersion)
		{
			count = Math.Clamp(count, 1, MaxVisibleCount);

			lock (_lockObject)
			{
				if (count > _desiredVisibleCount)
				{
					_desiredVisibleCount = count;
					_refreshPending = true;
					_refreshEvent.Set();
				}

				bool unchanged = knownVersion != null && knownVersion.Value == _version;

				int returnedCount = Math.Min(count, _visibleChanges.Count);
				List<ChangeRow>? rows = unchanged ? null : new List<ChangeRow>(returnedCount);
				int pendingDetails = 0;
				for (int idx = 0; idx < returnedCount; idx++)
				{
					ChangesRecord change = _visibleChanges[idx];

					bool hasDetails = _details.TryGetValue(change.Number, out PerforceChangeDetails? details);
					if (!hasDetails)
					{
						pendingDetails++;
					}

					if (rows != null)
					{
						ChangeRow row = new ChangeRow(change);
						if (hasDetails)
						{
							row.Types = GetTypes(details!);
						}
						if (_metadata.TryGetValue(change.Number, out ChangeMetadata? metadata))
						{
							row.Apply(metadata);
						}
						rows.Add(row);
					}
				}

				// Offer more when there are rows in hand that this request did not cover, or when the window
				// can still be widened. Once the request is already at MaxVisibleCount, or the window has hit
				// its cap with nothing older in the depot, there is nothing further to give - and saying
				// otherwise would leave the client asking for a bigger page on every scroll.
				bool hasMore = count < MaxVisibleCount
					&& (_visibleChanges.Count > returnedCount
						|| (!_reachedOldestChange && _maxChanges < MaxChangesCap));

				return new ChangeSnapshot(_version, unchanged, rows, _refreshInProgress || _refreshPending, hasMore, pendingDetails, _lastRefreshTime, _statusMessage, _errorMessage, _metadataError);
			}
		}

		async Task PollForUpdatesAsync(CancellationToken cancellationToken)
		{
			while (!cancellationToken.IsCancellationRequested)
			{
				Task nextRefreshTask = _refreshEvent.Task;
				TimeSpan delay = s_pollInterval;
				lock (_lockObject)
				{
					_refreshPending = false;
					_refreshInProgress = true;
				}

				try
				{
					Stopwatch timer = Stopwatch.StartNew();
					await RefreshAsync(cancellationToken);
					lock (_lockObject)
					{
						_statusMessage = $"Last update took {timer.ElapsedMilliseconds}ms";
						_errorMessage = null;
						_lastRefreshTime = DateTime.UtcNow;
					}
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					break;
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to refresh changes");
					lock (_lockObject)
					{
						// The page keeps the rows it already has and shows this alongside them.
						_errorMessage = ex is PerforceException ? ex.Message : $"{ex.GetType().Name}: {ex.Message}";
					}
					delay = s_retryInterval;
				}
				finally
				{
					lock (_lockObject)
					{
						_refreshInProgress = false;
					}
				}

				await Task.WhenAny(nextRefreshTask, Task.Delay(delay, cancellationToken));
			}
		}

		async Task RefreshAsync(CancellationToken cancellationToken)
		{
			using IPerforceConnection perforce = await ConnectAsync();

			string? stream = await perforce.GetCurrentStreamAsync(cancellationToken);
			lock (_lockObject)
			{
				_stream = stream;
			}

			ConfigFile config = await GetProjectConfigAsync();
			List<string> depotPaths = GetDepotPaths();
			string[] excludeChanges = config.GetValues("Options.ExcludeChanges", Array.Empty<string>()) ?? Array.Empty<string>();
			lock (_lockObject)
			{
				if (!_excludeChanges.SequenceEqual(excludeChanges))
				{
					_excludeChanges = excludeChanges;
					RebuildVisibleChanges();
					_version++;
				}
			}

			await UpdateChangesAsync(perforce, depotPaths, cancellationToken);
			await UpdateChangeDetailsAsync(perforce, config, cancellationToken);
			await UpdateMetadataAsync(stream, cancellationToken);
		}

		/// <summary>
		/// Reads changes for the sync paths. Two shapes of query, and the difference matters: an open-ended
		/// 'p4 changes -m N' is fast whatever N is, but one bounded from above by a revision - '...@N' or
		/// '...@&lt;=N' - makes the server walk the whole path's history, and took 38 seconds against
		/// Fortnite/Main where the open-ended form took 0.06. So paging back through history raises N on an
		/// open-ended query rather than asking for what lies below a change, and the only bounded query is
		/// the cheap '@newest+1,#head' that picks up new submits.
		/// </summary>
		async Task UpdateChangesAsync(IPerforceConnection perforce, List<string> depotPaths, CancellationToken cancellationToken)
		{
			for (; ; )
			{
				int maxChanges;
				bool needFullQuery;
				int newestChangeNumber;
				lock (_lockObject)
				{
					maxChanges = _maxChanges;
					needFullQuery = _queriedMaxChanges < maxChanges || _orderedChanges.Count == 0;
					newestChangeNumber = _orderedChanges.Count > 0 ? _orderedChanges[0].Number : -1;
				}

				List<ChangesRecord> changes;
				int distinctCount;
				if (needFullQuery)
				{
					changes = await Utility.EnumerateChanges(perforce, depotPaths, null, null, maxChanges, cancellationToken).ToListAsync(cancellationToken);
					distinctCount = changes.Select(x => x.Number).Distinct().Count();
				}
				else
				{
					changes = await Utility.EnumerateChanges(perforce, depotPaths, newestChangeNumber + 1, null, null, cancellationToken).ToListAsync(cancellationToken);
					distinctCount = -1;
				}

				FixUpRobomergeAuthors(changes);

				bool grew = false;
				lock (_lockObject)
				{
					if (needFullQuery)
					{
						_queriedMaxChanges = maxChanges;
						// Fewer than asked for means the sync paths hold nothing older.
						_reachedOldestChange = distinctCount < maxChanges;
					}

					bool modified = false;
					foreach (ChangesRecord change in changes)
					{
						if (!_changesByNumber.ContainsKey(change.Number))
						{
							modified = true;
						}
						_changesByNumber[change.Number] = change;
					}

					if (_changesByNumber.Count > maxChanges)
					{
						// Trimming back to the window means we no longer hold the oldest change the depot has.
						foreach (int number in _changesByNumber.Keys.OrderBy(x => x).Take(_changesByNumber.Count - maxChanges).ToList())
						{
							_changesByNumber.Remove(number);
							_details.Remove(number);
							_metadata.Remove(number);
						}
						_reachedOldestChange = false;
						modified = true;
					}

					if (modified)
					{
						_orderedChanges = _changesByNumber.Values.OrderByDescending(x => x.Number).ToList();
						RebuildVisibleChanges();
						_version++;
					}

					// Automated submits come in long runs, so the window that yields a page of visible rows is
					// not knowable up front. Widen it and go again, up to the cap.
					if (_visibleChanges.Count < _desiredVisibleCount && !_reachedOldestChange && _maxChanges < MaxChangesCap)
					{
						_maxChanges = Math.Min(MaxChangesCap, _maxChanges * 2);
						grew = true;
					}
				}

				if (!grew)
				{
					return;
				}
			}
		}

		/// <summary>
		/// Describes the visible changes that have no details yet, newest first, so the Type column fills in
		/// from the top of the list down. Only visible changes are described: filtered-out rows never show a
		/// Type, and on a stream like Fortnite/Main they are most of the window.
		/// </summary>
		async Task UpdateChangeDetailsAsync(IPerforceConnection perforce, ConfigFile config, CancellationToken cancellationToken)
		{
			string[] codeRules = Utility.GetCodeFilter(config);
			string[] uefnRules = Utility.GetUEFNFilter(config);

			List<int> queryChangeNumbers = new List<int>();
			lock (_lockObject)
			{
				foreach (ChangesRecord change in _visibleChanges.Take(_desiredVisibleCount))
				{
					if (!_details.ContainsKey(change.Number))
					{
						queryChangeNumbers.Add(change.Number);
					}
				}
			}

			if (queryChangeNumbers.Count == 0)
			{
				return;
			}

			bool reloadConfig = false;
			await foreach (PerforceChangeDetails details in Utility.EnumerateChangeDetails(perforce, queryChangeNumbers.ToAsyncEnumerable(), codeRules, uefnRules, cancellationToken))
			{
				lock (_lockObject)
				{
					_details[details.Number] = details;
					// Publish as each batch lands rather than at the end, so the column fills in progressively.
					_version++;
				}
				reloadConfig |= details.ContainsUgsConfig;
			}

			// A change touching UnrealGameSync.ini can move the badge layout and the exclude rules, so drop
			// the cached copy and let the next pass read it again.
			if (reloadConfig)
			{
				lock (_configLock)
				{
					_projectConfigTask = null;
				}
			}
		}

		/// <summary>
		/// CIS badges, votes and current users from the Horde UGS metadata endpoint - the same source the
		/// WinForms client uses. One ranged request covers every visible change.
		/// </summary>
		async Task UpdateMetadataAsync(string? stream, CancellationToken cancellationToken)
		{
			string? hordeUrl = DeploymentSettings.Instance.HordeUrl;
			if (String.IsNullOrEmpty(hordeUrl) || String.IsNullOrEmpty(stream))
			{
				return;
			}

			int minChange;
			int maxChange;
			lock (_lockObject)
			{
				if (_visibleChanges.Count == 0)
				{
					return;
				}
				int last = Math.Min(_desiredVisibleCount, _visibleChanges.Count) - 1;
				minChange = _visibleChanges[last].Number;
				maxChange = _visibleChanges[0].Number;
			}

			string? projectName = GetMetadataProject(_settings);
			string requestUrl = $"{hordeUrl.TrimEnd('/')}/ugs/api/metadata?stream={Uri.EscapeDataString(stream)}&minchange={minChange}&maxchange={maxChange}";
			if (projectName != null)
			{
				requestUrl += $"&project={Uri.EscapeDataString(projectName)}";
			}

			MetadataListResponse? response;
			try
			{
				using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				timeout.CancelAfter(TimeSpan.FromSeconds(20.0));
				response = await _httpClient.GetFromJsonAsync<MetadataListResponse>(requestUrl, s_jsonOptions, timeout.Token);
			}
			catch (Exception ex) when (!cancellationToken.IsCancellationRequested)
			{
				// Badges are supplementary; the change list is still useful without them.
				_logger.LogWarning(ex, "Unable to query Horde metadata at {Url}", requestUrl);
				lock (_lockObject)
				{
					_metadataError = $"CIS badges unavailable; retrying. {ex.Message}";
				}
				return;
			}

			if (response?.Items == null)
			{
				return;
			}

			lock (_lockObject)
			{
				_metadataError = null;
				// Windows UGS combines shared stream metadata with the selected project's metadata.
				// Project entries override matching badges; unrelated projects must never enter the row.
				Dictionary<int, ChangeMetadata> updates = response.Items
					.Where(x => String.IsNullOrEmpty(x.Project) || String.Equals(x.Project, projectName, StringComparison.OrdinalIgnoreCase))
					.GroupBy(x => x.Change)
					.ToDictionary(x => x.Key, x => ChangeMetadata.FromItems(x, _settings.UserName));
				foreach (int number in _metadata.Keys.Where(x => x >= minChange && x <= maxChange && !updates.ContainsKey(x)).ToArray())
				{
					_metadata.Remove(number);
					_version++;
				}
				foreach ((int number, ChangeMetadata metadata) in updates)
				{
					if (!_changesByNumber.ContainsKey(number))
					{
						continue;
					}
					// Badges are re-reported unchanged on most polls, so only count it as a change when the
					// row would actually draw differently.
					if (!_metadata.TryGetValue(number, out ChangeMetadata? existing) || existing.Signature != metadata.Signature)
					{
						_metadata[number] = metadata;
						_version++;
					}
				}
			}
		}

		Task<IPerforceConnection> ConnectAsync()
		{
			PerforceSettings perforceSettings = new PerforceSettings(PerforceSettings.Default);
			perforceSettings.ClientName = _settings.ClientName;
			perforceSettings.PreferNativeClient = true;
			if (!String.IsNullOrEmpty(_settings.ServerAndPort))
			{
				perforceSettings.ServerAndPort = _settings.ServerAndPort;
			}
			if (!String.IsNullOrEmpty(_settings.UserName))
			{
				perforceSettings.UserName = _settings.UserName;
			}
			return PerforceConnection.CreateAsync(perforceSettings, _logger);
		}

		/// <summary>
		/// The paths a change has to touch to appear in the list. PerforceMonitor.UpdateChangesAsync can also
		/// assemble a narrower set - the branch root, Engine and the project directory - but only when
		/// ShowChangesForAllProjects is clear, and nothing ever clears it, so the WinForms client always ends
		/// up listing the whole branch. Match that rather than showing a different set of changes here.
		/// </summary>
		List<string> GetDepotPaths()
		{
			return new List<string> { $"//{_settings.ClientName}{_settings.BranchPath}/..." };
		}

		/// <summary>
		/// RoboMerge submits carry the original author in the description; move it into the author column, as
		/// PerforceMonitor.UpdateChangesAsync does.
		/// </summary>
		static void FixUpRobomergeAuthors(List<ChangesRecord> changes)
		{
			const string RoboMergePrefix = "#ROBOMERGE-AUTHOR:";
			foreach (ChangesRecord change in changes)
			{
				if (change.Description == null || !change.Description.StartsWith(RoboMergePrefix, StringComparison.Ordinal))
				{
					continue;
				}

				int startIdx = RoboMergePrefix.Length;
				while (startIdx < change.Description.Length && change.Description[startIdx] == ' ')
				{
					startIdx++;
				}

				int endIdx = startIdx;
				while (endIdx < change.Description.Length && !Char.IsWhiteSpace(change.Description[endIdx]))
				{
					endIdx++;
				}

				if (endIdx > startIdx)
				{
					change.User = change.Description.Substring(startIdx, endIdx - startIdx);
					change.Description = "ROBOMERGE: " + change.Description.Substring(endIdx).TrimStart();
				}
			}
		}

		/// <summary>
		/// Recomputes <see cref="_visibleChanges"/>. Callers must hold the lock.
		/// </summary>
		void RebuildVisibleChanges()
		{
			string[] excludeChanges = _excludeChanges;
			List<ChangesRecord> visible = new List<ChangesRecord>(_orderedChanges.Count);
			foreach (ChangesRecord change in _orderedChanges)
			{
				if (!IsAutomatedChange(change, excludeChanges))
				{
					visible.Add(change);
				}
			}
			_visibleChanges = visible;
		}

		/// <summary>
		/// The WinForms client hides automated changes unless General.ShowAutomated is set: anything matching
		/// Options.ExcludeChanges from the project config, plus buildmachine submits other than lightmaps.
		/// See ShouldShowChange in WorkspaceControl.cs.
		/// </summary>
		static bool IsAutomatedChange(ChangesRecord change, string[] excludeChanges)
		{
			foreach (string excludeChange in excludeChanges)
			{
				if (Regex.IsMatch(change.Description ?? String.Empty, excludeChange, RegexOptions.IgnoreCase))
				{
					return true;
				}
			}

			return String.Equals(change.User, "buildmachine", StringComparison.OrdinalIgnoreCase)
				&& !(change.Description ?? String.Empty).Contains("lightmaps", StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Same classification the WinForms client uses to pick its Type badges.
		/// </summary>
		static List<string> GetTypes(PerforceChangeDetails details)
		{
			List<string> types = new List<string>();
			if (details.ContainsCode)
			{
				types.Add("Code");
			}
			if (details.ContainsContent)
			{
				types.Add("Content");
			}
			if (details.ContainsUEFN)
			{
				types.Add("UEFN");
			}
			if (types.Count == 0)
			{
				types.Add("Unknown");
			}
			return types;
		}

		/// <summary>
		/// Display name of the selected project.
		/// </summary>
		public static string? GetProjectName(UserWorkspaceSettings settings)
		{
			string path = settings.ProjectPath ?? String.Empty;
			int slash = path.LastIndexOf('/');
			string file = slash >= 0 ? path.Substring(slash + 1) : path;
			int dot = file.LastIndexOf('.');
			if (dot > 0 && file.EndsWith(".uproject", StringComparison.OrdinalIgnoreCase))
			{
				return file.Substring(0, dot).ToLowerInvariant();
			}
			return null;
		}

		/// <summary>
		/// EventMonitor scopes metadata by the project directory relative to the stream, not the filename.
		/// For example, Lyra uses samples/games/lyra; a root .uprojectdirs uses shared stream metadata only.
		/// </summary>
		internal static string? GetMetadataProject(UserWorkspaceSettings settings)
		{
			string path = (settings.ProjectPath ?? String.Empty).Replace('\\', '/').TrimStart('/');
			int slash = path.LastIndexOf('/');
			return slash > 0 ? path.Substring(0, slash).ToLowerInvariant() : null;
		}

		/// <summary>
		/// The author column, as WorkspaceControl.UpdateBuildListItem writes it: 'firstname.lastname' reads
		/// as 'Firstname Lastname', and a change submitted by a RoboMerge workspace is marked so the real
		/// author is not mistaken for whoever made the merge. The name here is already the original author -
		/// FixUpRobomergeAuthors lifted it out of the description - but the client name still names the bot.
		/// The WinForms annotation is behind General.AnnotateRobomerge, which defaults on and has no
		/// equivalent setting here, so it is unconditional.
		/// </summary>
		static string FormatAuthor(ChangesRecord change)
		{
			string author = Utility.FormatUserName(change.User);
			if (change.Client != null && change.Client.Contains("ROBOMERGE", StringComparison.OrdinalIgnoreCase))
			{
				author += " (robo)";
			}
			return author;
		}

		static string FirstLine(string description)
		{
			foreach (string line in description.Split('\n'))
			{
				string trimmed = line.Trim();
				if (trimmed.Length > 0)
				{
					return trimmed;
				}
			}
			return String.Empty;
		}

		/// <summary>
		/// What the metadata endpoint had to say about one change, reduced to what the row draws.
		/// </summary>
		internal sealed class ChangeMetadata
		{
			public List<BadgeRow> Badges { get; } = new List<BadgeRow>();
			public List<string> Users { get; } = new List<string>();
			public string? Verdict { get; private set; }
			public bool Investigating { get; private set; }
			public bool Starred { get; private set; }
			public bool SyncedByMe { get; private set; }

			/// <summary>
			/// Everything above, flattened, so two polls can be compared without walking the lists.
			/// </summary>
			public string Signature { get; private set; } = String.Empty;

			public static ChangeMetadata FromItems(IEnumerable<MetadataItem> items, string? currentUser)
			{
				Dictionary<string, MetadataBadge> badges = new Dictionary<string, MetadataBadge>(StringComparer.OrdinalIgnoreCase);
				Dictionary<string, MetadataUser> users = new Dictionary<string, MetadataUser>(StringComparer.OrdinalIgnoreCase);
				foreach (MetadataItem item in items.OrderBy(x => String.IsNullOrEmpty(x.Project) ? 0 : 1))
				{
					foreach (MetadataBadge badge in item.Badges ?? Enumerable.Empty<MetadataBadge>())
					{
						badges[badge.Name] = badge;
					}
					foreach (MetadataUser user in item.Users ?? Enumerable.Empty<MetadataUser>())
					{
						if (String.IsNullOrEmpty(user.User)) { continue; }
						users.TryGetValue(user.User, out MetadataUser? previous);
						users[user.User] = new MetadataUser
						{
							User = user.User,
							SyncTime = user.SyncTime ?? previous?.SyncTime,
							Vote = user.Vote ?? previous?.Vote,
							Investigating = user.Investigating ?? previous?.Investigating,
							Starred = user.Starred ?? previous?.Starred
						};
					}
				}
				return FromItem(new MetadataItem
				{
					Badges = badges.Values.OrderBy(x => x.Name, StringComparer.OrdinalIgnoreCase).ToList(),
					Users = users.Values.OrderBy(x => x.User, StringComparer.OrdinalIgnoreCase).ToList()
				}, currentUser);
			}

			public static ChangeMetadata FromItem(MetadataItem item, string? currentUser)
			{
				ChangeMetadata metadata = new ChangeMetadata();
				if (item.Badges != null)
				{
					foreach (MetadataBadge badge in item.Badges)
					{
						metadata.Badges.Add(new BadgeRow(badge.Name, badge.State, badge.Url));
					}
				}
				if (item.Users != null)
				{
					int good = 0;
					int bad = 0;
					foreach (MetadataUser user in item.Users)
					{
						if (!String.IsNullOrEmpty(user.User))
						{
							// Readable form for the Status column, matching the 'Used by {0}' list in
							// WorkspaceControl.UpdateBuildListItem. The raw name is still what the checks
							// below compare against.
							metadata.Users.Add(Utility.FormatUserName(user.User));
						}
						// EventMonitor.WasSyncedByCurrentUser: a SyncTime is a Syncing event, and one of the
						// current user's own marks the change as previously synced.
						if (user.SyncTime != null && String.Equals(user.User, currentUser, StringComparison.OrdinalIgnoreCase))
						{
							metadata.SyncedByMe = true;
						}
						if (user.Investigating == true)
						{
							metadata.Investigating = true;
						}
						if (user.Starred == true)
						{
							metadata.Starred = true;
						}
						// Votes mirror EventType.Good/Bad and the compile votes used by GetVerdict.
						switch ((user.Vote ?? String.Empty).ToLowerInvariant())
						{
							case "good":
							case "compilesuccess":
								good++;
								break;
							case "bad":
							case "compilefailure":
								bad++;
								break;
						}
					}
					// Same shape as EventMonitor.GetVerdict: both kinds present means mixed.
					metadata.Verdict = (good > 0 && bad > 0) ? "mixed" : (good > 0) ? "good" : (bad > 0) ? "bad" : null;
				}

				StringBuilder signature = new StringBuilder();
				signature.Append(metadata.Verdict).Append('|')
					.Append(metadata.Investigating ? '1' : '0')
					.Append(metadata.Starred ? '1' : '0')
					.Append(metadata.SyncedByMe ? '1' : '0');
				foreach (BadgeRow badge in metadata.Badges)
				{
					signature.Append('|').Append(badge.Name).Append('=').Append(badge.State).Append('@').Append(badge.Url);
				}
				foreach (string user in metadata.Users)
				{
					signature.Append('|').Append(user);
				}
				metadata.Signature = signature.ToString();

				return metadata;
			}
		}

		/// <summary>
		/// One row of the build list, as the client consumes it. Types is null while the describe for that
		/// change is still outstanding, which the client draws as a placeholder rather than as "Unknown".
		/// </summary>
		public sealed class ChangeRow
		{
			public int Number { get; }
			public List<string>? Types { get; set; }
			public string Author { get; }
			public string Description { get; }
			public string FullDescription { get; }
			public DateTime Time { get; }
			public List<BadgeRow> Badges { get; private set; } = new List<BadgeRow>();
			public List<string> Users { get; private set; } = new List<string>();
			public string? Verdict { get; private set; }
			public bool Investigating { get; private set; }
			public bool Starred { get; private set; }
			public bool SyncedByMe { get; private set; }

			public ChangeRow(ChangesRecord change)
			{
				Number = change.Number;
				Author = FormatAuthor(change);
				FullDescription = change.Description ?? String.Empty;
				Description = FirstLine(FullDescription);
				Time = change.Time;
			}

			internal void Apply(ChangeMetadata metadata)
			{
				Badges = metadata.Badges;
				Users = metadata.Users;
				Verdict = metadata.Verdict;
				Investigating = metadata.Investigating;
				Starred = metadata.Starred;
				SyncedByMe = metadata.SyncedByMe;
			}
		}

		public sealed record BadgeRow(string Name, string State, string? Url);

		public sealed record ChangeSnapshot(
			long Version,
			bool Unchanged,
			List<ChangeRow>? Changes,
			bool Refreshing,
			bool HasMore,
			int PendingDetails,
			DateTime? LastRefreshTime,
			string? Status,
			string? Error,
			string? MetadataError);

		internal sealed class MetadataListResponse
		{
			public long SequenceNumber { get; set; }
			public List<MetadataItem>? Items { get; set; }
		}

		internal sealed class MetadataItem
		{
			public int Change { get; set; }
			public string? Project { get; set; }
			public List<MetadataBadge>? Badges { get; set; }
			public List<MetadataUser>? Users { get; set; }
		}

		internal sealed class MetadataBadge
		{
			public string Name { get; set; } = String.Empty;
			public string State { get; set; } = String.Empty;
			public string? Url { get; set; }
		}

		internal sealed class MetadataUser
		{
			public string? User { get; set; }
			public long? SyncTime { get; set; }
			public string? Vote { get; set; }
			public bool? Investigating { get; set; }
			public bool? Starred { get; set; }
		}
	}
}
