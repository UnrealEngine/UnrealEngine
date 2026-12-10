// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using System.Threading.Channels;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Runs the one <see cref="Journey"/> it was constructed for: creates the journey's data folder (D-A-17), runs its legs
/// in dependency order over their declared <see cref="DeclaredLeg.DependsOn"/> (D-LC-9), and drives the journey's
/// <see cref="Journey.State"/> to a terminal state. Queueing and sequential advancement across journeys are the
/// orchestrator's responsibility (D-A-19); this type executes one journey, and completion is <see cref="RunAsync"/>
/// returning. One instance per run, bound to its journey at construction — so nothing here is keyed by journey id.
/// <para>
/// Output goes one place: the journey's own <see cref="Journey.Output"/>, which every reader of the journey subscribes
/// to. Persisting it to the journey's <c>output.log</c> is one such subscriber (<see cref="OutputLogWriter"/>),
/// registered as the run's folder is created and released when the run ends — so the log is a consumer of the output,
/// not the path a reader has to go through.
/// </para>
/// </summary>
[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "CA1001", Justification = "RunAsync owns this one-shot execution and disposes its cancellation source after cancellation callbacks finish.")]
sealed class JourneyExecution : IJourneyExecution
{
	readonly Journey _journey;
	readonly IAppDirectories<UnrealOnboardPlugin> _appDirectories;
	readonly ILogger<JourneyExecution> _logger;
	readonly Func<FileReference, TextWriter> _openOutputLog;
	readonly Action<string, string> _postNotification;

	readonly CancellationTokenSource _cancellation = new CancellationTokenSource();
	readonly object _cancellationGate = new object();
	readonly List<JourneyPersistenceFailure> _persistenceFailures = new List<JourneyPersistenceFailure>();
	Task? _cancelTask;
	bool _finished;
	int _started;
	JourneyResult? _result;

	/// <summary>Available only after cleanup and the final persistence attempts finish.</summary>
	public JourneyResult? Result => Volatile.Read(ref _result);

	public JourneyExecution(Journey journey, IAppDirectories<UnrealOnboardPlugin> appDirectories, ILogger<JourneyExecution> logger)
		: this(journey, appDirectories, logger, static file => new StreamWriter(file.FullName, append: true))
	{
	}

	internal JourneyExecution(
		Journey journey,
		IAppDirectories<UnrealOnboardPlugin> appDirectories,
		ILogger<JourneyExecution> logger,
		Func<FileReference, TextWriter> openOutputLog,
		Action<string, string>? postNotification = null)
	{
		_journey = journey;
		_appDirectories = appDirectories;
		_logger = logger;
		_openOutputLog = openOutputLog;
		_postNotification = postNotification ?? ((title, body) => ToolboxNotificationManager.PostNotification(title, body));

		// Last, so the journey and the execution that runs it are bound from the moment this instance exists and an
		// orchestrator never performs the attach itself.
		journey.AttachExecution(this);
	}

	/// <summary>
	/// Runs the journey to a terminal state — executing its legs in dependency order, one at a time, and setting its
	/// final <see cref="Journey.State"/>. Honors <paramref name="ct"/> alongside <see cref="Cancel"/> (either ends the
	/// journey <see cref="JourneyState.Cancelled"/>). The orchestrator invokes this only when idle.
	/// </summary>
	public async Task RunAsync(CancellationToken ct)
	{
		if (Interlocked.Exchange(ref _started, 1) != 0)
		{
			throw new InvalidOperationException("A journey execution can run only once.");
		}
		// journey.json (D-A-17): the transformed static record, its status and flight-plan context kept current across
		// the lifecycle. createdAt is stamped once, here at Running start — onto the journey and into every later write,
		// from this one clock read, so the two carry the same value.
		DateTimeOffset createdAt = DateTimeOffset.UtcNow;
		_journey.MarkStarted(createdAt);
		DirectoryReference? journeyDir = null;

		// Both signals mark the leg token immediately while cancellation callbacks drain asynchronously.
		await using CancellationTokenRegistration callerCancellation = ct.Register(Cancel);
		CancellationToken cancellationToken = _cancellation.Token;

		// Compute the outcome, then transition once at the end (no optimistic-then-override of a terminal state). Folder
		// resolution, creation, the log writer, and the first record write are inside the try so a setup fault still reaches
		// the finally cleanup and the terminal Failed transition.
		JourneyState outcome = JourneyState.Completed;
		List<OnboardRequirement> requirements = new List<OnboardRequirement>();
		OutputLogWriter? logWriter = null;
		try
		{
			try
			{
				journeyDir = JourneyPaths.JourneyDir(_appDirectories, _journey.Id);
				DirectoryReference.CreateDirectory(journeyDir);
			}
			catch (Exception)
			{
				journeyDir = null;
				_persistenceFailures.Add(new JourneyPersistenceFailure("journey.json", "prepare directory"));
				_persistenceFailures.Add(new JourneyPersistenceFailure("travel-package.json", "prepare directory"));
				_persistenceFailures.Add(new JourneyPersistenceFailure("output.log", "prepare directory"));
				throw;
			}

			// Journey data folder (D-A-17): the streamed output log, the run record, and the journey's own copy of the
			// travel-package data (staged just below). Leg-specific artifacts are staged by the legs themselves (e.g. the
			// deploy leg writes its boarding-pass.json ticket), not here.

			// Persisting the output is a subscriber to it, registered here — the folder it writes into exists, and no leg
			// has run yet, so the log carries the run's output from its first line.
			logWriter = new OutputLogWriter(_journey.Output, JourneyPaths.OutputLog(journeyDir), _logger, _journey.Id, _openOutputLog);

			// Running's record is on disk before the transition announces it: Journey.StateChanged is raised from inside
			// TryTransition, so a subscriber reading the journey's record on that signal has to find it there. The status
			// is passed in because the journey is still Queued until the transition below.
			WriteRecord(journeyDir, createdAt, JourneyState.Running);

			// The folder's self-contained copy of the package that seeded this journey (D-A-17): the resolved package's
			// catalog data, parsed on open with the catalog's own parser. Distinct from the deploy ticket the deploy leg
			// stages (boarding-pass.json); they share RawJson bytes today but are separate entities.
			WriteTravelPackage(journeyDir, _journey.Pass.RawJson);

			_journey.TryTransition(JourneyState.Running);

			IOutputWriter output = new JourneyLogWriter(this);
			cancellationToken.ThrowIfCancellationRequested();

			// Dependency order over the declared DependsOn edges (D-LC-9), computed before any leg runs so a graph that
			// cannot be ordered fails the journey with that cause instead of running a partial order.
			IReadOnlyList<ResolvedLeg> ordered = DependencyOrder(_journey.ExecutionLegs);

			// One leg at a time — running independent legs concurrently is deferred (D-LC-9). Fail-fast (REQ-F-8): the
			// first non-Completed leg ends the journey with its own outcome and starts no further leg, dependent on it
			// or not, so a leg whose dependency did not complete is never reached.
			foreach (ResolvedLeg leg in ordered)
			{
				cancellationToken.ThrowIfCancellationRequested();

				LegResult result = await leg.Instance.ExecuteAsync(leg.Declaration.Config, journeyDir, _journey.Pass, _journey.ExecutionContext, output, cancellationToken);
				cancellationToken.ThrowIfCancellationRequested();

				// Re-persist after every leg attempt, whatever its outcome: a leg writes context keys for a later,
				// dependent leg to read (D-LC-9), and this is what puts them on disk before that next leg starts. A leg
				// that throws instead of returning is covered by the terminal write, which snapshots the context too.
				WriteRecord(journeyDir, createdAt, _journey.State);

				if (result != LegResult.Completed)
				{
					outcome = result == LegResult.Cancelled ? JourneyState.Cancelled : JourneyState.Failed;
					break;
				}
			}
		}
		catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
		{
			outcome = JourneyState.Cancelled;
			Append(new OutputLine("cancelled", OutputSource.StdErr));
		}
		catch (OnboardRequirementException ex)
		{
			outcome = JourneyState.Failed;
			requirements.Add(ex.Requirement);
			Append(new OutputLine(ex.Requirement.Message, OutputSource.StdErr));
			_logger.LogWarning(ex, "Journey {JourneyId} could not meet an execution requirement.", _journey.Id);
		}
		catch (HordeToolException ex)
		{
			outcome = JourneyState.Failed;
			OnboardRequirement requirement = OnboardInputPreparation.FromHordeFailure(ex);
			requirements.Add(requirement);
			Append(new OutputLine(requirement.Message, OutputSource.StdErr));
			_logger.LogWarning(ex, "Journey {JourneyId} could not resolve its Horde tool.", _journey.Id);
			// Toolbox may be in the tray while a journey runs, and only sign-in needs the user to act outside the journey.
			if (ex.Kind == HordeToolFailureKind.AuthenticationRequired)
			{
				_postNotification("Unreal Onboard: Horde sign-in required", "Sign in to Horde in Toolbox Settings, then run the journey again.");
			}
		}
		catch (Exception ex)
		{
			outcome = JourneyState.Failed;
			Append(new OutputLine($"journey failed: {ex.Message}", OutputSource.StdErr));
			_logger.LogError(ex, "Journey {JourneyId} failed.", _journey.Id);
		}
		finally
		{
			// Unsubscribes the log writer and releases its file handle, flushing what its batching still holds. The
			// journey's output store outlives the run; its log does not, so a line published after the run ends reaches
			// the journey's readers without reopening the file the run already released.
#pragma warning disable CA1508 // Directory setup can fail before assigning a log writer.
			if (logWriter != null)
			{
				await logWriter.DisposeAsync();
				_persistenceFailures.AddRange(logWriter.Failures);
			}
#pragma warning restore CA1508
		}

		// A fault setting the journey's folder up leaves it Queued, which no terminal state is reachable from (D-A-10), so
		// the run passes through Running to record the outcome it reached. A no-op for a run that announced Running itself.
		_journey.TryTransition(JourneyState.Running);
		_journey.TryTransition(outcome);

		DateTimeOffset endedAt = DateTimeOffset.UtcNow;
		_journey.MarkEnded(endedAt);
		if (journeyDir != null)
		{
			WriteRecord(journeyDir, createdAt, _journey.State, endedAt);
		}
		Task? cancellation;
		lock (_cancellationGate)
		{
			_finished = true;
			cancellation = _cancelTask;
		}
		if (cancellation != null)
		{
			await ObserveCancellationAsync(cancellation);
		}
		await callerCancellation.DisposeAsync();
		_cancellation.Dispose();
		Volatile.Write(ref _result, new JourneyResult(_journey.Id, _journey.State, endedAt,
			Array.AsReadOnly(requirements.ToArray()),
			_persistenceFailures.Count == 0 ? JourneyPersistenceStatus.Succeeded : JourneyPersistenceStatus.Failed,
			Array.AsReadOnly(_persistenceFailures.Distinct().ToArray())));
	}

	/// <inheritdoc/>
	public void Cancel()
	{
		lock (_cancellationGate)
		{
			if (!_finished)
			{
				_cancelTask ??= _cancellation.CancelAsync();
			}
		}
	}

	async Task ObserveCancellationAsync(Task cancellation)
	{
		try
		{
			await cancellation;
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "A cancellation callback failed for journey {JourneyId}.", _journey.Id);
		}
	}

	// Kahn's algorithm over the declared DependsOn edges: every leg follows the legs it depends on, and legs that no
	// longer wait on anything run in declaration order — so a package with no edges at all runs exactly as declared.
	// Iterative, so a cycle surfaces as a LegDependencyException rather than a hang or an unbounded recursion.
	internal static IReadOnlyList<ResolvedLeg> DependencyOrder(IReadOnlyList<ResolvedLeg> legs)
	{
		Dictionary<string, ResolvedLeg> byId = new Dictionary<string, ResolvedLeg>(legs.Count);
		foreach (ResolvedLeg leg in legs)
		{
			if (!byId.TryAdd(leg.Declaration.Id, leg))
			{
				throw new LegDependencyException($"Two legs are declared with the id '{leg.Declaration.Id}'; a leg depending on that id could mean either.");
			}
		}

		// How many dependencies each leg is still waiting on, and which legs wait on each one. A leg's DependsOn list is
		// deduplicated first, so a repeated entry cannot leave it waiting on a dependency that already ran.
		Dictionary<string, int> waitingOn = new Dictionary<string, int>(legs.Count);
		Dictionary<string, List<ResolvedLeg>> dependents = new Dictionary<string, List<ResolvedLeg>>(legs.Count);
		Queue<ResolvedLeg> ready = new Queue<ResolvedLeg>();
		foreach (ResolvedLeg leg in legs)
		{
			HashSet<string> dependencies = new HashSet<string>(leg.Declaration.DependsOn);
			foreach (string dependency in dependencies)
			{
				if (!byId.ContainsKey(dependency))
				{
					throw new LegDependencyException($"Leg '{leg.Declaration.Id}' depends on '{dependency}', which this package declares no leg with.");
				}
				if (!dependents.TryGetValue(dependency, out List<ResolvedLeg>? waiting))
				{
					waiting = new List<ResolvedLeg>();
					dependents.Add(dependency, waiting);
				}
				waiting.Add(leg);
			}

			waitingOn[leg.Declaration.Id] = dependencies.Count;
			if (dependencies.Count == 0)
			{
				ready.Enqueue(leg);
			}
		}

		List<ResolvedLeg> ordered = new List<ResolvedLeg>(legs.Count);
		while (ready.Count > 0)
		{
			ResolvedLeg leg = ready.Dequeue();
			ordered.Add(leg);
			if (!dependents.TryGetValue(leg.Declaration.Id, out List<ResolvedLeg>? waiting))
			{
				continue;
			}
			foreach (ResolvedLeg dependent in waiting)
			{
				if (--waitingOn[dependent.Declaration.Id] == 0)
				{
					ready.Enqueue(dependent);
				}
			}
		}

		if (ordered.Count != legs.Count)
		{
			// Every dependency names a declared leg, so a leg that never became ready is waiting on one that never runs:
			// a cycle. Named, so the message points at the entries whose DependsOn has to change.
			IEnumerable<string> cycle = legs.Select(leg => leg.Declaration.Id).Where(id => waitingOn[id] > 0);
			throw new LegDependencyException($"Legs '{string.Join("', '", cycle)}' depend on each other in a cycle, so no order runs them.");
		}
		return ordered;
	}

	// Writes the journey record to journey.json (overwrite), composed from the journey as it stands at this moment:
	// <paramref name="status"/> and a fresh snapshot of its flight-plan context, so a key a leg wrote mid-run is on disk
	// from the next write on. The status is a parameter rather than a read of Journey.State because the Running-start
	// write precedes the transition it records. <paramref name="endedAt"/> is set only by the terminal write. Guarded:
	// the record write is a known-throwing I/O call whose failure must not abort the run — output.log stays canonical —
	// so a fault is logged and execution continues.
	void WriteRecord(DirectoryReference journeyDir, DateTimeOffset createdAt, JourneyState status, DateTimeOffset? endedAt = null)
	{
		try
		{
			JourneyRecord record = new JourneyRecord
			{
				Id = _journey.Id,
				DisplayName = _journey.DisplayName,
				PackageIdentifier = _journey.Pass.Identifier,
				CreatedAt = createdAt,
				EndedAt = endedAt,
				Status = status,
				FlightPlan = _journey.Context.Snapshot(),
			};
			string json = JsonSerializer.Serialize(record, UnrealOnboardJson.Options);
			File.WriteAllText(JourneyPaths.Record(journeyDir).FullName, json);
		}
		catch (Exception ex)
		{
			_persistenceFailures.Add(new JourneyPersistenceFailure("journey.json", "write"));
			_logger.LogError(ex, "Failed to write {Path} for journey {JourneyId}.", JourneyPaths.Record(journeyDir).FullName, _journey.Id);
		}
	}

	// Writes the resolved package's catalog data to travel-package.json, verbatim (RawJson is already JSON — the string
	// is written, not re-serialized). Guarded like the record write: a fault is logged and the run continues, since
	// output.log stays canonical.
	void WriteTravelPackage(DirectoryReference journeyDir, string rawJson)
	{
		try
		{
			File.WriteAllText(JourneyPaths.TravelPackage(journeyDir).FullName, rawJson);
		}
		catch (Exception ex)
		{
			_persistenceFailures.Add(new JourneyPersistenceFailure("travel-package.json", "write"));
			_logger.LogError(ex, "Failed to write {Path} for journey.", JourneyPaths.TravelPackage(journeyDir).FullName);
		}
	}

	// Publishes the line into the journey's output, which is where every reader of it — the on-disk log included — takes
	// it from.
	void Append(OutputLine line) => _journey.Output.Publish(line);

	// The sink handed to leg executors: every line lands in the journey's output.
	sealed class JourneyLogWriter : IOutputWriter
	{
		readonly JourneyExecution _execution;

		public JourneyLogWriter(JourneyExecution execution) => _execution = execution;

		public void Write(OutputLine line) => _execution.Append(line);
	}

	/// <summary>Buffers one complete output snapshot and owns the writer through final flush and disposal.</summary>
	sealed class OutputLogWriter : IAsyncDisposable
	{
		const int FlushEvery = 32;
		readonly FileReference _file;
		readonly ILogger _logger;
		readonly string _journeyId;
		readonly IDisposable _subscription;
		readonly Func<FileReference, TextWriter> _openWriter;
		readonly Channel<IReadOnlyList<OutputLine>> _snapshots;
		readonly Task _writeTask;
		readonly List<JourneyPersistenceFailure> _failures = new List<JourneyPersistenceFailure>();
		TextWriter? _writer;
		int _written;
		int _sinceFlush;
		bool _faulted;

		public IReadOnlyList<JourneyPersistenceFailure> Failures => _failures;

		public OutputLogWriter(OutputStore output, FileReference file, ILogger logger, string journeyId, Func<FileReference, TextWriter> openWriter)
		{
			_file = file;
			_logger = logger;
			_journeyId = journeyId;
			_openWriter = openWriter;
			_snapshots = Channel.CreateBounded<IReadOnlyList<OutputLine>>(new BoundedChannelOptions(1)
			{
				FullMode = BoundedChannelFullMode.DropOldest,
				SingleReader = true,
				AllowSynchronousContinuations = false,
			});
			_subscription = output.SubscribeInline(snapshot => _snapshots.Writer.TryWrite(snapshot));
			_writeTask = Task.Run(WriteAsync);
		}

		async Task WriteAsync()
		{
			await foreach (IReadOnlyList<OutputLine> snapshot in _snapshots.Reader.ReadAllAsync())
			{
				if (_faulted)
				{
					continue;
				}
				try
				{
					for (; _written < snapshot.Count; _written++)
					{
						_writer ??= _openWriter(_file);
						await _writer.WriteLineAsync(JsonSerializer.Serialize(snapshot[_written], UnrealOnboardJson.LogOptions));
						if (++_sinceFlush >= FlushEvery)
						{
							await _writer.FlushAsync();
							_sinceFlush = 0;
						}
					}
				}
				catch (Exception ex)
				{
					_faulted = true;
					_failures.Add(new JourneyPersistenceFailure("output.log", "write"));
					_logger.LogError(ex, "Failed to write output for journey {JourneyId}.", _journeyId);
				}
			}
		}

		public async ValueTask DisposeAsync()
		{
			_subscription.Dispose();
			_snapshots.Writer.TryComplete();
			await _writeTask;
			try
			{
				if (_writer != null)
				{
					await _writer.DisposeAsync();
				}
			}
			catch (Exception ex)
			{
				_failures.Add(new JourneyPersistenceFailure("output.log", "flush"));
				_logger.LogError(ex, "Failed to flush output for journey {JourneyId}.", _journeyId);
			}
			finally
			{
				_writer = null;
			}
		}
	}
}
