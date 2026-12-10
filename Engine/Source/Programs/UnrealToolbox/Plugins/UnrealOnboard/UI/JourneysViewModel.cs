// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Diagnostics;
using Avalonia.Controls;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// View-model for the journeys surface (list/detail). The list holds journey <b>rows</b> of two kinds: a full
/// <see cref="JourneyViewModel"/> (streamed output, its own state subscription) for each queued or running journey, and a
/// lightweight <see cref="JourneySummaryViewModel"/> for each persisted terminal journey projected from the coordinator's
/// <see cref="IUnrealOnboardCoordinator.History"/>. The on-disk scan is deferred to view open
/// (<see cref="OnActivatedAsync"/>, D-A-24) rather than run at startup; the shimmer shows while it runs. History
/// changes (a rescan or a per-id refresh) arrive via <c>HistoryChanged</c> on a background thread and are marshaled to
/// the UI thread before touching <see cref="Items"/>. A terminal summary replaces its live VM and releases that VM's
/// subscriptions, while queued and running rows update through their own <c>StateChanged</c> subscriptions.
/// </summary>
partial class JourneysViewModel : ObservableObject, IDisposable
{
	readonly UnrealOnboardViewModel _owner;
	readonly Action<Journey>? _retryJourney;
	readonly Action<string>? _openLog;
	readonly IUnrealOnboardCoordinator _coordinator;
	readonly ILogger<JourneysViewModel>? _logger;
	readonly Dictionary<string, JourneyRowViewModel> _byId = new Dictionary<string, JourneyRowViewModel>(StringComparer.OrdinalIgnoreCase);
	volatile bool _disposed;
	bool _reconcilingHistory;
	bool _historyReconcilePending;

	// Shimmer floor so a fast/warm scan doesn't flicker the skeleton on and off (mirrors the catalog load). Settable so
	// tests drop it to 0.
	internal int MinShimmerMs { get; set; } = 400;

	// Monotonic activation id: only the latest activation clears the shimmer, so toggling the surface off/on within the
	// floor doesn't let an earlier call's finally clear it while a later scan is still pending.
	int _activationGeneration;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(CanOpenSelectedInWindow))]
	JourneyRowViewModel? _selectedJourney;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(ShowListSkeleton))]
	[NotifyPropertyChangedFor(nameof(ShowEmptyState))]
	bool _isLoadingHistory;

	public ObservableCollection<JourneyRowViewModel> Items { get; } = new ObservableCollection<JourneyRowViewModel>();

	[ObservableProperty]
	bool _isHistoryVisible = true;

	public IReadOnlyList<JourneyRowViewModel> SidebarItems => Items
		.Where(row => row.State is JourneyState.Queued or JourneyState.Running)
		.Concat(Items.Where(row => row.State is not (JourneyState.Queued or JourneyState.Running))
			.OrderByDescending(row => row.CreatedAt).Take(5)).ToArray();

	[RelayCommand]
	public void SelectJourney(JourneyRowViewModel row)
	{
		SelectedJourney = row;
		IsHistoryVisible = false;
	}

	public bool HasJourneys => Items.Count > 0;

	// The list shimmer shows while the on-disk history scan runs and there is nothing to show yet; live rows (from the
	// active set) render immediately, so the skeleton never hides existing content.
	public bool ShowListSkeleton => IsLoadingHistory && !HasJourneys;

	// Empty FTUE only once the scan has settled with nothing to show — suppressed under the shimmer so it can't flash.
	public bool ShowEmptyState => !IsLoadingHistory && !HasJourneys;

	// Placeholder slots the skeleton row panel repeats over — a fixed set of dummy items, no real data.
	public IReadOnlyList<int> SkeletonSlots { get; } = Enumerable.Repeat(0, 6).ToList();

	// A full detail row opens in a standalone window — a live journey, or a past one already loaded on selection.
	// A summary that has not yet upgraded (still loading, or the load failed) cannot.
	public bool CanOpenSelectedInWindow => SelectedJourney is JourneyViewModel;

	public JourneysViewModel(UnrealOnboardViewModel owner, IUnrealOnboardCoordinator coordinator, ILogger<JourneysViewModel>? logger = null, Action<Journey>? retry = null, Action<string>? openLog = null)
	{
		_owner = owner;
		_retryJourney = retry;
		_openLog = openLog;
		_coordinator = coordinator;
		_logger = logger;
		_coordinator.JourneyAdded += OnJourneyAdded;
		_coordinator.HistoryChanged += OnHistoryChanged;
		RebuildActive();
		ReconcileHistory();
	}

	public void Dispose()
	{
		if (_disposed)
		{
			return;
		}
		_disposed = true;
		_coordinator.JourneyAdded -= OnJourneyAdded;
		_coordinator.HistoryChanged -= OnHistoryChanged;
		foreach (JourneyRowViewModel vm in Items)
		{
			vm.PropertyChanged -= OnRowChanged;
			(vm as IDisposable)?.Dispose();
		}
	}

	public JourneyRowViewModel? Find(string journeyId) => _byId.GetValueOrDefault(journeyId);

	/// <summary>
	/// Scans the on-disk journey history and shows it, with the shimmer up while it runs. Triggered when the Journeys
	/// surface opens (not at startup, D-A-24). Overlapping scans coalesce in the coordinator; the resulting summary set
	/// is mapped into rows via <c>HistoryChanged</c>.
	/// </summary>
	public async Task OnActivatedAsync()
	{
		int generation = ++_activationGeneration;
		long started = Environment.TickCount64;
		IsLoadingHistory = true;
		try
		{
			await _coordinator.RefreshHistoryAsync(CancellationToken.None);
			long remaining = MinShimmerMs - (Environment.TickCount64 - started);
			if (remaining > 0)
			{
				await Task.Delay((int)remaining);
			}
		}
		catch (Exception ex)
		{
			// A scan fault is a recoverable UI convenience: the list keeps whatever it has and the shimmer still clears.
			_logger?.LogError(ex, "Failed to scan the journey history on view open.");
		}
		finally
		{
			// Only the latest activation clears the shimmer; a superseded one leaves it up for the pending scan.
			if (generation == _activationGeneration)
			{
				IsLoadingHistory = false;
			}
		}
	}

	// Builds a full VM per live/active journey (running + queued + finished-this-session). The on-disk history is not
	// read here — it is scanned on view open.
	void RebuildActive()
	{
		foreach (Journey journey in _coordinator.Active)
		{
			if (!_byId.ContainsKey(journey.Id))
			{
#pragma warning disable CA2000 // InsertRow transfers ownership to this view model, which disposes every owned row.
				JourneyViewModel row = new JourneyViewModel(_coordinator, journey, logger: _logger, retry: _retryJourney, openLog: _openLog);
#pragma warning restore CA2000
				InsertRow(row);
			}
		}
		SelectedJourney ??= Items.Count > 0 ? Items[0] : null;
		RaiseListState();
	}

	// On selecting an on-disk-only summary, load it into a full detail VM (D-A-17): re-parse travel-package.json,
	// read journey.json, and seed the journey's output from output.log — all off the UI thread (the log read can be
	// large/slow), then swap the row in place so the same JourneyDetailView drives both live and past journeys. A superseded selection (the row
	// changed or was dropped while loading) discards the stale result; a failure surfaces a clear error on the
	// row rather than crashing.
	partial void OnSelectedJourneyChanged(JourneyRowViewModel? value)
	{
		if (value is JourneySummaryViewModel summary)
		{
			_pendingOpen = OpenSummaryAsync(summary);
		}
	}

	// The in-flight on-open reconstruction, exposed so a test can await the background swap deterministically.
	Task? _pendingOpen;
	internal Task? PendingOpen => _pendingOpen;

	async Task OpenSummaryAsync(JourneySummaryViewModel summary)
	{
		JourneyViewModel? full = await Task.Run(() => TryLoadPast(summary.Id));
		if (_disposed)
		{
			full?.Dispose();
			return;
		}
		JourneyDispatch.Post(() =>
		{
			if (_disposed)
			{
				full?.Dispose();
				return;
			}
			// Superseded: selection moved on (or the row was dropped by a rescan) while reconstructing — drop the result.
			if (!ReferenceEquals(SelectedJourney, summary) || !_byId.ContainsKey(summary.Id))
			{
				(full as IDisposable)?.Dispose();
				return;
			}
			if (full is null)
			{
				summary.ReconstructionError = "This journey's data could not be read. It may have been removed or is corrupt.";
				return;
			}
			// ReplaceRow moves the selection onto the reconstructed full VM (the summary was the selected row).
			ReplaceRow(summary, full);
		});
	}

	// Loads the past journey and builds its detail VM off the UI thread (reads journey.json + travel-package.json
	// + output.log). Null on any read/parse failure, so the caller surfaces a clear error.
	JourneyViewModel? TryLoadPast(string journeyId)
	{
		try
		{
			Journey? past = _coordinator.LoadPastJourney(journeyId);
			return past is null ? null : new JourneyViewModel(_coordinator, past, isHistorical: true, logger: _logger, retry: _retryJourney, openLog: _openLog);
		}
		catch (Exception ex)
		{
			_logger?.LogError(ex, "Failed to load journey {JourneyId} for the detail view.", journeyId);
			return null;
		}
	}

	void OnHistoryChanged() => JourneyDispatch.Post(() =>
	{
		if (!_disposed)
		{
			ReconcileHistory();
		}
	});

	// Maps the coordinator's history into summary rows. Running and queued journeys keep their full VMs. Once a terminal
	// record is available, its summary replaces the live row and releases that row's output subscription, which lets the
	// coordinator reclaim the in-memory journey. A live row's own times come from its journey, not from here.
	void ReconcileHistory()
	{
		if (_reconcilingHistory)
		{
			_historyReconcilePending = true;
			return;
		}

		_reconcilingHistory = true;
		try
		{
			do
			{
				_historyReconcilePending = false;
				ReconcileHistoryPass();
			}
			while (_historyReconcilePending);
		}
		finally
		{
			_reconcilingHistory = false;
		}
	}

	void ReconcileHistoryPass()
	{
		Dictionary<string, JourneySummary> historyById = _coordinator.History
			.ToDictionary(summary => summary.Id, summary => summary, StringComparer.OrdinalIgnoreCase);
		HashSet<string> activeIds = new HashSet<string>(_coordinator.Active.Select(j => j.Id), StringComparer.OrdinalIgnoreCase);

		Dictionary<string, JourneySummary> desired = historyById
			.Where(pair => !activeIds.Contains(pair.Key) || pair.Value.Status is JourneyState.Completed or JourneyState.Failed or JourneyState.Cancelled)
			.ToDictionary(pair => pair.Key, pair => pair.Value, StringComparer.OrdinalIgnoreCase);

		// Drop historical rows no longer present (folder removed off-app, or the id has gone live).
		foreach (JourneyRowViewModel row in Items.Where(row => row.IsHistorical).ToArray())
		{
			if (!desired.ContainsKey(row.Id))
			{
				RemoveRow(row);
			}
		}

		// Add each summary at its sorted position; refresh an existing summary row only when its projection actually
		// changed, so a rescan that re-reads an unchanged terminal journey doesn't churn the row or drop the selection.
		foreach (JourneySummary summary in desired.Values)
		{
			if (!_byId.TryGetValue(summary.Id, out JourneyRowViewModel? existing))
			{
				InsertRow(new JourneySummaryViewModel(summary));
			}
			else if (activeIds.Contains(summary.Id) && existing is JourneyViewModel)
			{
				JourneySummaryViewModel terminal = new JourneySummaryViewModel(summary);
				int targetIndex = IndexFor(terminal);
				ReplaceRow(existing, terminal);
				int currentIndex = Items.IndexOf(terminal);
				int reorderedIndex = currentIndex < targetIndex ? targetIndex - 1 : targetIndex;
				if (currentIndex != reorderedIndex)
				{
					Items.Move(currentIndex, reorderedIndex);
				}
			}
			else if (existing is JourneySummaryViewModel current && !current.Matches(summary))
			{
				ReplaceRow(current, new JourneySummaryViewModel(summary));
			}
		}

		SelectedJourney ??= Items.Count > 0 ? Items[0] : null;
		RaiseListState();
	}

	// Coordinator events signal a changed snapshot. Reconcile every accepted ID after coalesced notifications.
	void OnJourneyAdded(Journey _) => JourneyDispatch.Post(() =>
	{
		if (_disposed)
		{
			return;
		}
		foreach (Journey journey in _coordinator.Active)
		{
			if (_byId.TryGetValue(journey.Id, out JourneyRowViewModel? existing))
			{
				if (existing is JourneyViewModel || journey.State is JourneyState.Completed or JourneyState.Failed or JourneyState.Cancelled)
				{
					continue;
				}
				RemoveRow(existing);
			}
			JourneyViewModel vm = new JourneyViewModel(_coordinator, journey, logger: _logger, retry: _retryJourney, openLog: _openLog);
			InsertRow(vm);
			SelectedJourney ??= vm;
		}
		ReconcileHistory();
	});

	// Display order: live/active rows lead (queued + running, in arrival order), then historical rows by CreatedAt
	// descending (newest first). Each row is inserted at its ordered slot, with no Clear()+rebuild,
	// and live rows are never re-created (which would reset their streamed output).
	void InsertRow(JourneyRowViewModel row)
	{
		Debug.Assert(!_byId.ContainsKey(row.Id), "A row for this id already exists; inserting again would orphan the existing row's subscriptions.");
		row.PropertyChanged += OnRowChanged;
		_byId[row.Id] = row;
		Items.Insert(IndexFor(row), row);
	}

	int IndexFor(JourneyRowViewModel row)
	{
		int firstHistorical = FirstHistoricalIndex();
		if (!row.IsHistorical)
		{
			// A live row joins the end of the leading live section.
			return firstHistorical;
		}
		// A historical row slots into the trailing section, keeping CreatedAt descending.
		for (int i = firstHistorical; i < Items.Count; i++)
		{
			if (Items[i].IsHistorical && Items[i].CreatedAt < row.CreatedAt)
			{
				return i;
			}
		}
		return Items.Count;
	}

	int FirstHistoricalIndex()
	{
		for (int i = 0; i < Items.Count; i++)
		{
			if (Items[i].IsHistorical)
			{
				return i;
			}
		}
		return Items.Count;
	}

	void RemoveRow(JourneyRowViewModel row)
	{
		row.PropertyChanged -= OnRowChanged;
		_byId.Remove(row.Id);
		Items.Remove(row);
		(row as IDisposable)?.Dispose();
		if (ReferenceEquals(SelectedJourney, row))
		{
			SelectedJourney = Items.Count > 0 ? Items[0] : null;
		}
	}

	void ReplaceRow(JourneyRowViewModel old, JourneyRowViewModel updated)
	{
		old.PropertyChanged -= OnRowChanged;
		updated.PropertyChanged += OnRowChanged;
		int index = Items.IndexOf(old);
		bool wasSelected = ReferenceEquals(SelectedJourney, old);
		_byId[updated.Id] = updated;
		if (index >= 0)
		{
			Items[index] = updated;
		}
		else
		{
			Items.Add(updated);
		}
		OnPropertyChanged(nameof(SidebarItems));
		(old as IDisposable)?.Dispose();
		if (wasSelected)
		{
			SelectedJourney = updated;
		}
	}

	void OnRowChanged(object? sender, PropertyChangedEventArgs args)
	{
		if (args.PropertyName is nameof(JourneyRowViewModel.State) or nameof(JourneyRowViewModel.CreatedAt))
		{
			OnPropertyChanged(nameof(SidebarItems));
		}
	}

	void RaiseListState()
	{
		OnPropertyChanged(nameof(SidebarItems));
		OnPropertyChanged(nameof(HasJourneys));
		OnPropertyChanged(nameof(ShowListSkeleton));
		OnPropertyChanged(nameof(ShowEmptyState));
	}

	/// <summary>Reveals the root journeys folder in the OS file manager — the empty-state affordance, where no journey
	/// row exists to reveal its own folder.</summary>
	public void OpenJourneysLocation() => _owner.OpenJourneysRootLocation();
	public bool CanOpenJourneysLocation => _openLog != null;

	/// <summary>Opens the selected journey in its own window (full rows — live or reconstructed; see <see cref="CanOpenSelectedInWindow"/>).</summary>
	public void OpenSelectedInWindow()
	{
		if (SelectedJourney is JourneyViewModel journey)
		{
			_owner.OpenJourneyWindow(journey);
		}
	}
}

/// <summary>
/// Base for a journey list row, resolved to a detail view by type via <c>DataTemplate</c> (mirroring the
/// <see cref="OutputLineViewModel"/> base+concrete pattern). Two concretes: the lightweight
/// <see cref="JourneySummaryViewModel"/> — a cheap <c>journey.json</c> projection with no output and no
/// <see cref="Journey"/> — for an on-disk-only journey, and the full <see cref="JourneyViewModel"/> for a live/active
/// one. The list binds the shared row surface declared here (display name, status glyph/flags, time); the detail
/// surface switches on the concrete type.
/// </summary>
abstract partial class JourneyRowViewModel : ObservableObject
{
	[ObservableProperty]
	bool _isNavigationSelected;

	public abstract string Id { get; }
	public abstract string DisplayName { get; }
	public abstract JourneyState State { get; }
	public abstract bool IsHistorical { get; }

	/// <summary>
	/// The journey's creation time, or null when unknown (a still-queued live journey has no persisted record yet);
	/// null renders blank rather than a fabricated default.
	/// </summary>
	public abstract DateTimeOffset? CreatedAt { get; }

	public string StateText => State.ToString();

	/// <summary>Whether a creation time is known, so the row hides the time line rather than showing an empty gap.</summary>
	public bool HasTime => CreatedAt is not null;

	/// <summary>Local short date + time for the row; blank when the time is unknown.</summary>
	public string TimeText => CreatedAt is DateTimeOffset created ? created.LocalDateTime.ToString("g") : "";

	public string Glyph => State switch
	{
		JourneyState.Running => "●",
		JourneyState.Queued => "○",
		JourneyState.Completed => "✓",
		JourneyState.Failed => "✗",
		JourneyState.Cancelled => "⊘",
		_ => "•",
	};

	// Journey state exposed as CSS-like flags; the view maps each to a host theme brush via styles.
	public bool IsRunning => State == JourneyState.Running;
	public bool IsCompleted => State == JourneyState.Completed;
	public bool IsFailed => State == JourneyState.Failed;
	public bool IsIdle => State is not (JourneyState.Running or JourneyState.Completed or JourneyState.Failed);
}

/// <summary>
/// A lightweight list row for an on-disk-only journey — the cheap <c>journey.json</c> projection carried by
/// <see cref="JourneySummary"/> (id, display name, status, time). It reads no <c>output.log</c> and holds no
/// <see cref="Journey"/>; reconstructing the full journey when it is opened is a separate step.
/// </summary>
sealed partial class JourneySummaryViewModel : JourneyRowViewModel
{
	readonly JourneySummary _summary;

	public JourneySummaryViewModel(JourneySummary summary) => _summary = summary;

	public override string Id => _summary.Id;
	public override string DisplayName => _summary.DisplayName;
	public override JourneyState State => _summary.Status;
	public override bool IsHistorical => true;
	public override DateTimeOffset? CreatedAt => _summary.CreatedAt;

	/// <summary>Set when on-open reconstruction fails (the record/package data went missing/corrupt since the scan); the
	/// summary detail shows this message rather than the row upgrading to the full journey view. Null while intact.</summary>
	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(HasReconstructionError))]
	string? _reconstructionError;

	/// <summary>Whether a reconstruction error is showing, so the detail reveals the message line.</summary>
	public bool HasReconstructionError => ReconstructionError is not null;

	/// <summary>True when this row already projects the given summary (record value-equality), so a rescan that re-reads
	/// an unchanged journey doesn't churn the row.</summary>
	public bool Matches(JourneySummary other) => _summary == other;
}

/// <summary>
/// A journey row + detail over a domain <see cref="Journey"/> — live (a reference whose <see cref="Journey.State"/>
/// mutates as it runs) or loaded from its on-disk record, which is the same type with no
/// <see cref="Journey.Execution"/> attached. One detail surface either way — package label + avatar, start time +
/// duration, status, and output — so one <c>JourneyDetailView</c> renders both, sourcing everything from the journey
/// itself. Output is one path for both: a subscription to <see cref="Journey.Output"/>, which hands over the lines so
/// far and every line after them, coalesced onto the UI thread. A loaded journey is terminal, so nothing more arrives
/// for it and <see cref="CanCancel"/> is false. <see cref="Dispose"/> releases the subscriptions.
/// </summary>
partial class JourneyViewModel : JourneyRowViewModel, IDisposable
{
	readonly IUnrealOnboardCoordinator _coordinator;

	// The domain journey this row is over — live or loaded from its record.
	readonly Journey _journey;
	readonly Action<Journey>? _retry;
	readonly Action<string>? _openLog;

	// The package backs the detail's label + avatar + facets (journey.Pass, re-parsed from the folder for a loaded one).
	readonly TravelPackage _package;
	readonly PackageAvatar _avatar;
	readonly string _id;
	readonly string _displayName;
	readonly bool _isHistorical;

	// Output is coalesced: the journey's store hands over the whole of its output on every line, from whichever thread
	// published it, and the latest snapshot drains through a single UI-thread post.
	readonly object _pendingLock = new object();
	IReadOnlyList<OutputLine>? _pendingOutput;
	OnboardProgressSnapshot? _pendingProgress;
	IReadOnlyList<OnboardPhase>? _phaseSnapshot;
	readonly JourneyBarstacks _barstacks = new JourneyBarstacks();
	bool _flushScheduled;
	volatile bool _disposed;

	// The journey's output subscription, released on dispose.
	readonly IDisposable _outputSubscription;
	readonly IDisposable _progressSubscription;

	// How much of the journey's output this row has rendered — the UI thread's own count, so a snapshot is drawn from
	// where the last one left off rather than redrawn whole.
	int _rendered;

	/// <summary>
	/// Wraps the journey — its package (label + avatar + facets), its state, and its lifecycle times — and subscribes
	/// for state + output updates.
	/// </summary>
	public JourneyViewModel(IUnrealOnboardCoordinator coordinator, Journey journey, bool isHistorical = false, ILogger? logger = null, Action<Journey>? retry = null, Action<string>? openLog = null)
	{
		_coordinator = coordinator;
		_journey = journey;
		_retry = retry;
		_openLog = openLog;
		_exportLogger = logger;
		_package = journey.Pass;
		_id = journey.Id;
		_displayName = journey.DisplayName;
		_isHistorical = isHistorical;
		_avatar = PackageAvatar.For(_package.Identifier);

		// Claiming the pending drain over the subscribe coalesces the output so far with anything published while the row is
		// being built. Historical output is immutable and rendered before the row is attached. A live row uses the same
		// dispatcher path as every later snapshot, so Lines has one owner.
		lock (_pendingLock)
		{
			_flushScheduled = true;
		}
		_outputSubscription = journey.Output.SubscribeInline(OnOutputSnapshot);
		_progressSubscription = journey.Output.SubscribeProgressInline(OnProgressSnapshot);
		if (_isHistorical)
		{
			FlushPendingOutput();
		}
		else
		{
			JourneyDispatch.Post(FlushPendingOutput);
		}

		_coordinator.StateChanged += OnStateChanged;
	}

	/// <summary>The domain journey this row is over.</summary>
	internal Journey Journey => _journey;

	/// <summary>
	/// Builds an independent VM over the same journey for a standalone window — its own subscriptions and lifetime, so
	/// closing the window never disturbs this list row.
	/// </summary>
	internal JourneyViewModel CloneForWindow() => new JourneyViewModel(_coordinator, _journey, _isHistorical, _exportLogger, _retry, _openLog);

	public void Dispose()
	{
		if (_disposed)
		{
			return;
		}
		_disposed = true;
		_coordinator.StateChanged -= OnStateChanged;
		_outputSubscription.Dispose();
		_progressSubscription.Dispose();
	}

	public override string Id => _id;
	public string Identifier => _package.Identifier;
	public override string DisplayName => _displayName;
	public override bool IsHistorical => _isHistorical;

	/// <summary>The detail title — the package's own user-facing label, falling back to its identifier (D-3.3).</summary>
	public string Title => _package.Label ?? _package.Identifier;

	/// <summary>The package's avatar initials + palette index, rendered via the shared catalog avatar presentation.</summary>
	public string Initials => _avatar.Initials;
	public int AvatarPaletteIndex => _avatar.PaletteIndex;

	/// <summary>The package's generic facets (e.g. the Perforce stream), shown as label/value rows in the detail.</summary>
	public IReadOnlyList<Facet> Facets => _package.Facets;
	public bool HasFacets => Facets.Count > 0;

	// The domain journey's mutable, thread-safe state — a loaded journey's is the terminal status its record persisted.
	public override JourneyState State => _journey.State;

	// Both lifecycle times are the journey's own, read through on every access: its run stamps them (or its record
	// carried them, for one loaded from disk), and Refresh raises the change once the state transition that stamped
	// them arrives. Null until stamped — a queued journey has no start time, a running one no end time — so the row
	// renders blank rather than a fabricated value.
	public override DateTimeOffset? CreatedAt => _journey.CreatedAt;

	/// <summary>Whether a run duration is known (both endpoints present, end not before start).</summary>
	public bool HasDuration => CreatedAt is DateTimeOffset start && _journey.EndedAt is DateTimeOffset end && end >= start;

	/// <summary>Compact run duration (start → end); blank while running or when either endpoint is unknown.</summary>
	public string DurationText => HasDuration ? FormatDuration(_journey.EndedAt!.Value - CreatedAt!.Value) : "";

	static string FormatDuration(TimeSpan d)
	{
		if (d.TotalHours >= 1)
		{
			return $"{(int)d.TotalHours}h {d.Minutes}m {d.Seconds}s";
		}
		return d.TotalMinutes >= 1 ? $"{d.Minutes}m {d.Seconds}s" : $"{d.Seconds}s";
	}

	public ObservableCollection<OutputLineViewModel> Lines { get; } = new ObservableCollection<OutputLineViewModel>();

	public ObservableCollection<OutputLineViewModel> LogLines { get; } = new ObservableCollection<OutputLineViewModel>();
	public ObservableCollection<OutputLineViewModel> DisplayedLines => ShowRawOutput ? Lines : LogLines;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(DisplayedLines))]
	bool _showRawOutput;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(HasStructuredProgress))]
	[NotifyPropertyChangedFor(nameof(ProgressRowHeight))]
	IReadOnlyList<JourneyPhaseViewModel> _phases = Array.Empty<JourneyPhaseViewModel>();

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(HasSummaryCards))]
	IReadOnlyList<JourneySummaryCard> _summaryCards = Array.Empty<JourneySummaryCard>();

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(ProgressRowHeight))]
	bool _isWideProgressLayout;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(LogFollowText))]
	[NotifyPropertyChangedFor(nameof(ToggleLogFollowText))]
	bool _isFollowingLog = true;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(HasStructuredProgress))]
	[NotifyPropertyChangedFor(nameof(ProgressRowHeight))]
	bool _hasProgress;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(ProgressText))]
	double _overallProgress;

	public bool HasStructuredProgress => HasProgress || Phases.Count > 0;
	public GridLength ProgressRowHeight => HasStructuredProgress ? new GridLength(IsWideProgressLayout ? 1.25 : 1, GridUnitType.Star) : GridLength.Auto;
	public string ProgressText => $"{OverallProgress:0.#}% complete";
	public bool HasSummaryCards => SummaryCards.Count > 0;
	public string LogFollowText => IsFollowingLog ? "Following" : "Paused";
	public string ToggleLogFollowText => IsFollowingLog ? "Pause" : "Resume";
	public void ToggleLogFollow() => IsFollowingLog = !IsFollowingLog;

	public bool CanRetry => _retry != null && State is JourneyState.Failed or JourneyState.Cancelled;

	public void Retry()
	{
		if (CanRetry)
		{
			_retry?.Invoke(_journey);
		}
	}

	// Only a journey still in flight can be cancelled; a journey loaded from its record is terminal, so never.
	public bool CanCancel => State is JourneyState.Running or JourneyState.Queued;

	// The on-disk log folder exists once the journey has started running; a still-queued journey has none yet.
	public bool CanOpenLog => _openLog != null && State is not JourneyState.Queued;

	// Shimmer the output console while the journey is running but has produced no output yet — covers the gap
	// where deploy.exe is being provisioned/launched, before the first line streams in.
	public bool ShowOutputSkeleton => IsRunning && Lines.Count == 0;

	// State notifications can coalesce across journeys. Read this row's current state on every signal.
	void OnStateChanged(Journey _)
	{
		if (!_disposed)
		{
			JourneyDispatch.Post(() =>
			{
				if (!_disposed)
				{
					Refresh();
				}
			});
		}
	}

	// Runs under the journey's output lock, so it only takes the snapshot and hands the draw to the UI thread. Snapshots
	// supersede one another — each carries the whole output — so a burst of lines drains through one post.
	void OnOutputSnapshot(IReadOnlyList<OutputLine> snapshot)
	{
		if (_disposed)
		{
			return;
		}
		lock (_pendingLock)
		{
			_pendingOutput = snapshot;
			if (_flushScheduled)
			{
				return;
			}
			_flushScheduled = true;
		}
		Dispatcher.UIThread.Post(FlushPendingOutput);
	}

	void FlushPendingOutput()
	{
		IReadOnlyList<OutputLine>? snapshot;
		OnboardProgressSnapshot? progress;
		lock (_pendingLock)
		{
			snapshot = _pendingOutput;
			progress = _pendingProgress;
			_pendingOutput = null;
			_pendingProgress = null;
			_flushScheduled = false;
		}
		if (_disposed)
		{
			return;
		}
		if (snapshot != null)
		{
			for (; _rendered < snapshot.Count; _rendered++)
			{
				AppendLine(snapshot[_rendered]);
			}
		}
		if (progress != null)
		{
			HasProgress = progress.Percent.HasValue;
			OverallProgress = progress.Percent.GetValueOrDefault();
			bool barsChanged = _barstacks.Apply(progress);
			if (barsChanged || !ReferenceEquals(_phaseSnapshot, progress.Phases))
			{
				_phaseSnapshot = progress.Phases;
				Phases = progress.Phases.Select((phase, index) => new JourneyPhaseViewModel(phase, index + 1, _barstacks.ForPhase(phase.Id))).ToArray();
				SummaryCards = Phases.SelectMany(phase => new[]
				{
					new JourneySummaryCard(phase, true, phase.Barstacks.Where(bar => bar.IsDiskSpace && bar.HasValues).ToArray()),
					new JourneySummaryCard(phase, false, phase.Barstacks.Where(bar => !bar.IsDiskSpace && bar.HasValues).ToArray()),
				}).Where(card => card.Barstacks.Count > 0).OrderByDescending(card => card.IsDiskSpace).ToArray();
			}
		}
	}

	void OnProgressSnapshot(OnboardProgressSnapshot snapshot)
	{
		if (_disposed)
		{
			return;
		}
		lock (_pendingLock)
		{
			_pendingProgress = snapshot;
			if (_flushScheduled)
			{
				return;
			}
			_flushScheduled = true;
		}
		Dispatcher.UIThread.Post(FlushPendingOutput);
	}

	void AppendLine(OutputLine line)
	{
		bool wasEmpty = Lines.Count == 0;
		Lines.Add(new RawOutputLineViewModel(line));
		if (LogOutputLineViewModel.FromOutput(line) is LogOutputLineViewModel message)
		{
			LogLines.Add(message);
		}
		if (wasEmpty)
		{
			OnPropertyChanged(nameof(ShowOutputSkeleton));
		}
	}

	/// <summary>Re-reads state and the lifecycle times from the domain journey after a coordinator <c>StateChanged</c>.</summary>
	public void Refresh()
	{
		if (_disposed)
		{
			return;
		}
		// The transition that reaches here is the one that stamped the time it carries: Running the start time, terminal
		// the end time — so a journey that starts or finishes this session shows its time and its duration.
		OnPropertyChanged(nameof(CreatedAt));
		OnPropertyChanged(nameof(HasTime));
		OnPropertyChanged(nameof(TimeText));
		OnPropertyChanged(nameof(HasDuration));
		OnPropertyChanged(nameof(DurationText));
		OnPropertyChanged(nameof(State));
		OnPropertyChanged(nameof(StateText));
		OnPropertyChanged(nameof(CanCancel));
		OnPropertyChanged(nameof(CanRetry));
		OnPropertyChanged(nameof(CanOpenLog));
		OnPropertyChanged(nameof(Glyph));
		OnPropertyChanged(nameof(IsRunning));
		OnPropertyChanged(nameof(IsCompleted));
		OnPropertyChanged(nameof(IsFailed));
		OnPropertyChanged(nameof(IsIdle));
		OnPropertyChanged(nameof(ShowOutputSkeleton));
	}

	public void Cancel() => _coordinator.Cancel(Id);

	/// <summary>Reveals this journey's on-disk log folder in the OS file manager.</summary>
	public void OpenLogLocation() => _openLog?.Invoke(Id);
}

sealed record JourneySummaryCard(JourneyPhaseViewModel Phase, bool IsDiskSpace, IReadOnlyList<JourneyBarstackViewModel> Barstacks)
{
	public string Title => IsDiskSpace ? "Disk Space" : "CleanSync totals";
	public string OwnerText => $"{Phase.Number}. {Phase.Label}";
}

sealed class JourneyPhaseViewModel
{
	readonly OnboardPhase _phase;

	public JourneyPhaseViewModel(OnboardPhase phase, int number, IReadOnlyList<JourneyBarstackViewModel> barstacks)
	{
		_phase = phase;
		Number = number;
		Barstacks = barstacks;
	}

	public int Id => _phase.Id;
	public int Number { get; }
	public IReadOnlyList<JourneyBarstackViewModel> Barstacks { get; }
	public string Label => _phase.Label;
	public string? FailureMessage => _phase.FailureMessage;
	public bool HasFailureMessage => !String.IsNullOrEmpty(FailureMessage);
	public string? AttentionMessage => _phase.AttentionMessage;
	public bool HasAttentionMessage => AttentionMessage != null;
	public bool NeedsAttention => HasAttentionMessage && !IsFailed;
	public bool IsActive => !NeedsAttention && _phase.Status == OnboardPhaseStatus.Active;
	public bool IsCompleted => !NeedsAttention && _phase.Status == OnboardPhaseStatus.Completed;
	public bool IsFailed => _phase.Status == OnboardPhaseStatus.Failed;
	public bool IsPending => !NeedsAttention && _phase.Status == OnboardPhaseStatus.Pending;
	public string StatusText => NeedsAttention ? "Needs attention" : _phase.Status switch
	{
		OnboardPhaseStatus.Active => "Active",
		OnboardPhaseStatus.Completed => "Completed",
		OnboardPhaseStatus.Failed => "Reported failure",
		_ => "Pending",
	};
}

/// <summary>Marshals an action onto the Avalonia UI thread (inline if already on it). Coordinator events may fire
/// on a background thread, so view-models route state/output updates through this.</summary>
static class JourneyDispatch
{
	public static void Post(Action action)
	{
		if (Dispatcher.UIThread.CheckAccess())
		{
			action();
		}
		else
		{
			Dispatcher.UIThread.Post(action);
		}
	}
}

/// <summary>
/// Base for a rendered journey-output line, resolved to a view by type via <c>DataTemplate</c>. The default is
/// <see cref="RawOutputLineViewModel"/> (verbatim text coloured by stdout/stderr); a leg or output-type can
/// contribute a specialized subtype plus its own <c>DataTemplate</c> for richer rendering (e.g. a deploy
/// structured-log viewer). That specialized view is deferred — the generic detail surface only hosts and dispatches.
/// </summary>
abstract class OutputLineViewModel
{
}

/// <summary>The raw fallback line — the verbatim text, coloured by its source stream (stderr red, stdout grey).</summary>
sealed class RawOutputLineViewModel : OutputLineViewModel
{
	public RawOutputLineViewModel(OutputLine line)
	{
		Text = line.Text;
		IsError = line.Source == OutputSource.StdErr;
	}

	public string Text { get; }
	public bool IsError { get; }

	/// <summary>Short stream tag for the gutter — "err" for stderr, blank for stdout.</summary>
	public string SourceText => IsError ? "err" : "";
}
