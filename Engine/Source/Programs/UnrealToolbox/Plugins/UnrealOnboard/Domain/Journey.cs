// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Lifecycle state of a journey. <see cref="Queued"/> and <see cref="Running"/> are non-terminal;
/// <see cref="Completed"/>, <see cref="Failed"/>, and <see cref="Cancelled"/> are terminal (D-A-10).
/// </summary>
enum JourneyState
{
	Queued,
	Running,
	Completed,
	Failed,
	Cancelled,
}

/// <summary>
/// A confirmed unit of deployment work: a resolved <see cref="TravelPackage"/>, the <see cref="ResolvedLeg"/>s to
/// execute (each the package's declaration paired with the leg that implements it, D-LC-9), and the shared
/// <see cref="IFlightPlanContext"/> the flight plan froze at confirm. Built at flight-plan confirmation and mutated
/// through its lifecycle — state and times — by the <see cref="IJourneyExecution"/> it binds while it runs, or built
/// from the <see cref="JourneyRecord"/> a past run persisted (<see cref="FromRecord"/>), which is the same journey with
/// no execution behind it.
/// <para>
/// <see cref="Id"/> is a minted unique id — distinct from the boarding-pass identifier so the same pass can
/// run repeatedly (D-A-27, D-A-19) — and keys the journey's on-disk folder (D-A-17). <see cref="DisplayName"/>
/// (pass label + start time) is what the journeys view and notifications show. A class, not a record,
/// because <see cref="State"/> mutates over the journey's lifetime.
/// </para>
/// </summary>
sealed class Journey
{
	public string Id { get; }
	public string DisplayName { get; }
	public TravelPackage Pass { get; }

	/// <summary>
	/// The legs this journey runs, in the package's declaration order — the run orders execution by each
	/// <see cref="ResolvedLeg.Declaration"/>'s <see cref="DeclaredLeg.DependsOn"/>, not by this list's order.
	/// </summary>
	public IReadOnlyList<ResolvedLeg> Legs { get; }

	/// <summary>
	/// The journey's shared key/value store: the user's flight-plan input, frozen at confirm by each leg's
	/// <see cref="ILeg.SeedContext"/>, plus whatever a leg writes for a later, dependent leg to read as the journey runs.
	/// Its snapshot is what the journey record persists.
	/// </summary>
	public IFlightPlanContext Context { get; }

	/// <summary>
	/// The journey's output — every line its run produces, and every reader of them. Always present: a journey that has
	/// yet to run starts empty, and one built from a record (<see cref="FromRecord"/>) starts holding what its log
	/// carried, so a consumer subscribes the same way whichever it has.
	/// </summary>
	public OutputStore Output { get; }

	readonly object _stateLock = new object();
	JourneyState _state;
	IJourneyExecution? _execution;
	DateTimeOffset? _createdAt;
	DateTimeOffset? _endedAt;

	/// <summary>
	/// When this journey's run started — stamped by its execution as the run begins, or read back from the record of a
	/// journey loaded from disk. Null until it starts: a journey waiting in the queue has no start time (and no record,
	/// D-A-17). Read freely (thread-safe).
	/// </summary>
	public DateTimeOffset? CreatedAt
	{
		get
		{
			lock (_stateLock)
			{
				return _createdAt;
			}
		}
	}

	/// <summary>
	/// When this journey's run ended — stamped by its execution at the terminal transition, or read back from the record
	/// of a journey loaded from disk. Null while it has not ended, so a duration is known only once both times are.
	/// Read freely (thread-safe).
	/// </summary>
	public DateTimeOffset? EndedAt
	{
		get
		{
			lock (_stateLock)
			{
				return _endedAt;
			}
		}
	}

	/// <summary>
	/// Current lifecycle state. Read freely (thread-safe); change only via <see cref="TryTransition"/>, which
	/// enforces the legal lifecycle DAG (D-A-10). Observe changes via <see cref="StateChanged"/> rather than polling.
	/// </summary>
	public JourneyState State
	{
		get
		{
			lock (_stateLock)
			{
				return _state;
			}
		}
	}

	/// <summary>
	/// The execution running this journey, or null if it has never run in this process — a journey loaded from disk is
	/// an already-settled record and never has one attached (D-A-27). Read freely (thread-safe); set only via
	/// <see cref="AttachExecution"/>.
	/// </summary>
	public IJourneyExecution? Execution
	{
		get
		{
			lock (_stateLock)
			{
				return _execution;
			}
		}
	}

	/// <summary>
	/// Raised on each successful <see cref="TryTransition"/>, carrying the state moved to. Raised on the thread that
	/// transitioned the journey — UI consumers marshal to the Dispatcher.
	/// </summary>
	public event Action<JourneyState>? StateChanged;

	public Journey(string id, string displayName, TravelPackage pass, IFlightPlanContext context, IReadOnlyList<ResolvedLeg> legs)
		: this(id, displayName, pass, context, legs, JourneyState.Queued, createdAt: null, endedAt: null, output: Array.Empty<OutputLine>())
	{
	}

	Journey(string id, string displayName, TravelPackage pass, IFlightPlanContext context, IReadOnlyList<ResolvedLeg> legs, JourneyState state, DateTimeOffset? createdAt, DateTimeOffset? endedAt, IReadOnlyList<OutputLine> output)
	{
		Id = id;
		DisplayName = displayName;
		Pass = pass;
		Context = context;
		Legs = legs;
		Output = new OutputStore(output);
		_state = state;
		_createdAt = createdAt;
		_endedAt = endedAt;
	}

	/// <summary>
	/// The journey a <see cref="JourneyRecord"/> persisted (<c>journey.json</c>, D-A-17), paired with the
	/// <paramref name="pass"/> re-parsed from the same folder's <c>travel-package.json</c> and the
	/// <paramref name="output"/> read from its <c>output.log</c>: its id, display name, times, terminal state, and
	/// flight-plan context all read straight off the record. The output is handed in already read, because the domain
	/// reads no files itself; it seeds <see cref="Output"/>, which nothing publishes to afterwards — the run that wrote
	/// those lines ended in an earlier process. Its state is set directly rather than
	/// through <see cref="TryTransition"/> because it is a settled fact being read back, not a move this process is
	/// making — an outcome reached in an earlier process has no path through the live lifecycle DAG (D-A-10). Named
	/// rather than offered as a constructor overload so the confirm path's <c>new Journey(...)</c> cannot reach it: a
	/// journey the user just confirmed has no record to load and always starts <see cref="JourneyState.Queued"/>.
	/// <para>
	/// Only a terminal record loads, which is the whole of what bypassing the DAG is for. A non-terminal state belongs to
	/// a journey this process is running, which the ordinary constructor and <see cref="TryTransition"/> already reach; a
	/// record persisted <see cref="JourneyState.Running"/> with nothing live behind it is reconciled to
	/// <see cref="JourneyState.Failed"/> before it gets here (D-A-27), and a <see cref="JourneyState.Queued"/> journey
	/// has no record at all.
	/// </para>
	/// </summary>
	/// <exception cref="ArgumentException"><paramref name="record"/>'s status is non-terminal.</exception>
	internal static Journey FromRecord(JourneyRecord record, TravelPackage pass, IReadOnlyList<ResolvedLeg> legs, IReadOnlyList<OutputLine> output)
	{
		if (record.Status is JourneyState.Queued or JourneyState.Running)
		{
			throw new ArgumentException($"A journey loaded from its record must be terminal; '{record.Status}' is not.", nameof(record));
		}
		return new Journey(
			record.Id,
			record.DisplayName,
			pass,
			new FlightPlanContext(record.FlightPlan),
			legs,
			record.Status,
			record.CreatedAt,
			record.EndedAt,
			output);
	}

	/// <summary>
	/// Binds the <see cref="IJourneyExecution"/> that runs this journey. A journey has one run, so a second attach
	/// throws rather than replacing the first — atomically, so two racing callers cannot both find it unattached. Only a
	/// <see cref="JourneyState.Queued"/> journey attaches: an execution binds before it starts its journey running, so a
	/// journey already past Queued either has the execution that moved it or is a settled record from an earlier process.
	/// </summary>
	/// <exception cref="InvalidOperationException">An execution is already attached, or the journey is not queued.</exception>
	public void AttachExecution(IJourneyExecution execution)
	{
		lock (_stateLock)
		{
			if (_execution != null)
			{
				throw new InvalidOperationException($"Journey '{Id}' already has an execution attached.");
			}
			if (_state != JourneyState.Queued)
			{
				throw new InvalidOperationException($"Journey '{Id}' is {_state}, so an execution cannot attach to it; only a queued journey starts a run.");
			}
			_execution = execution;
		}
	}

	/// <summary>
	/// Stamps <see cref="CreatedAt"/> as the run begins, from the execution's own clock — the same value it writes to the
	/// journey's record, so the journey and its record never disagree about when it started. A journey starts once, so a
	/// second stamp throws rather than moving a time already taken — atomically, as <see cref="AttachExecution"/> does.
	/// </summary>
	/// <exception cref="InvalidOperationException">The journey already has a start time.</exception>
	internal void MarkStarted(DateTimeOffset startedAt)
	{
		lock (_stateLock)
		{
			if (_createdAt != null)
			{
				throw new InvalidOperationException($"Journey '{Id}' already started at {_createdAt:O}; its start time is stamped once.");
			}
			_createdAt = startedAt;
		}
	}

	/// <summary>
	/// Stamps <see cref="EndedAt"/> at the run's terminal transition, from the same clock as the record's. A journey ends
	/// once — its terminal state is final (D-A-10) — so a second stamp throws rather than moving a time already taken.
	/// </summary>
	/// <exception cref="InvalidOperationException">The journey already has an end time.</exception>
	internal void MarkEnded(DateTimeOffset endedAt)
	{
		lock (_stateLock)
		{
			if (_endedAt != null)
			{
				throw new InvalidOperationException($"Journey '{Id}' already ended at {_endedAt:O}; its end time is stamped once.");
			}
			_endedAt = endedAt;
		}
	}

	/// <summary>
	/// Attempts a lifecycle transition, atomically, raising <see cref="StateChanged"/> if it takes. Returns false (and
	/// changes nothing, raising nothing) if the move is illegal — terminal states are final, so e.g. Completed→Running
	/// is rejected rather than corrupting the journey.
	/// </summary>
	public bool TryTransition(JourneyState next)
	{
		lock (_stateLock)
		{
			if (!IsLegalTransition(_state, next))
			{
				return false;
			}
			_state = next;
		}

		// Raised outside the lock: a subscriber runs arbitrary code, which under _stateLock would block every State read.
		StateChanged?.Invoke(next);
		return true;
	}

	static bool IsLegalTransition(JourneyState from, JourneyState to) => from switch
	{
		JourneyState.Queued => to is JourneyState.Running or JourneyState.Cancelled,
		JourneyState.Running => to is JourneyState.Completed or JourneyState.Failed or JourneyState.Cancelled,
		_ => false,   // Completed / Failed / Cancelled are terminal
	};
}
