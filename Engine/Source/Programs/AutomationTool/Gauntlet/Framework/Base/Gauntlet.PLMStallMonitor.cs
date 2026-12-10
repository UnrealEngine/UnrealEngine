// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;

namespace Gauntlet
{
	/// <summary>
	/// Process Lifetime Management state of a running application as observed by the platform
	/// </summary>
	public enum EPLMState
	{
		Running,
		Constrained,
		Suspending, // transitional: the platform has asked the application to suspend and it has not settled yet
		Suspended
	}

	/// <summary>
	/// Platform-owned watch that ends an application held out of the Running PLM state past a window. The owning IAppInstance creates it at launch, exposes it through IWithAppMonitor and supplies the device verbs; the window rules live here and touch no test type.
	/// </summary>
	public abstract class PLMStallMonitor
	{
		// One device query every few seconds is plenty for a window of a minute; the timer ticks faster so the clocks keep second granularity.
		public const double PollIntervalSeconds = 5;
		private const int TickPeriodMs = 1000;
		// While off the timer only has to notice the application's exit, so it ticks slowly.
		private const int IdleTickPeriodMs = 10000;
		// Budget for one device command (query or recovery); a command that honours it fails at expiry instead of hanging the poll or holding the verdict open.
		// A tool that also resists the kill holds its task a few seconds past this (the platform's kill at expiry has its own short wait); the hard limit still ends the stall.
		public const int DeviceCommandTimeoutMs = 20000;
		// Floor for the window and the span a state stays confirmed after a poll answers: one timed-out query and the polls around it must not read as silence,
		// and at the floor this leaves two poll intervals to issue a recovery before the hard limit's command-and-poll margin.
		public const double MinimumWindowSeconds = DeviceCommandTimeoutMs / 1000.0 + 3 * PollIntervalSeconds;
		// A stall is asked for its diagnostics once a second poll, issued this long after the first stalled one, still reads it stalled: one poll can catch a transient constrain
		// (a notification holds a title Constrained for a second or two), two a full interval apart cannot. That is well ahead of the half-window recovery, which can clear
		// what the device is showing; the capture runs off the tick.
		public const double DiagnosticsAfterStalledSeconds = PollIntervalSeconds;
		// A capture holds the stall's recovery back while it runs, but no longer than this: a screenshot lands within seconds, and a capture still running past it is on a
		// device that will not answer, which must not cost the stall its recovery attempt.
		public const double CaptureHoldSeconds = 2 * PollIntervalSeconds;
		// A hold is admitted only when its end leaves this much before the recovery's cut-off: two tick periods, so at least one full tick survives timer jitter.
		private const double TicksReservedAfterHoldSeconds = 2 * TickPeriodMs / 1000.0;

		/// <summary>Names the watched application in log lines, e.g. the package and the device.</summary>
		protected string AppDescription { get; }

		/// <summary>Seconds out of the Running state before the verdict, after the floor.</summary>
		public double WindowSeconds { get; }

		// A title never confirmed may still be launching, so the no-coverage warning waits for the owner's launch wait, at least a full window.
		private readonly double NeverConfirmedGraceSeconds;

		// Everything below is read and written under StateLock; device commands run in tasks, so the lock is never held across one.
		private readonly object StateLock = new object();
		private Timer TickTimer;
		private bool bEnabled = true;
		// UTC stamps throughout, so a DST change on the agent cannot move the clock. Observation restarts at each switch-on: the never-confirmed grace counts from here.
		private DateTime EnabledSince;
		private bool bStopped;
		private AppMonitorVerdict VerdictValue;
		// After the verdict the terminate is retried while the application still runs, one attempt at a time; a run of faulting ticks stops the watch.
		private bool bTerminateInFlight;
		private DateTime? LastTerminateFinished;
		private int ConsecutiveTickFaults;
		private const int MaxConsecutiveTickFaults = 5;
		// A state change is dated to the poll's issue time so a slow query does not delay the clock.
		private Task<(EPLMState? State, string Failure)> PollTask;
		private DateTime PollIssued = DateTime.MinValue;
		// Set at a switch-on while a poll is in flight: that poll finishes (so no second query overlaps it) but its answer is not applied.
		private bool bDiscardPendingPoll;
		// Likewise for a recovery in flight at a switch-on: it keeps the recovery slot until it returns, so no second command overlaps it, and its outcome is not reported.
		private bool bDiscardPendingRecovery;
		// Harvest time of the last poll that returned a state; the state counts as confirmed while this is recent.
		private DateTime? LastConfirmed;
		// Issue time of that poll; an at-window verdict after a recovery needs a state observed after the recovery finished.
		private DateTime? LastConfirmedIssued;
		// The recovery command in flight, if any (result null on success, else the reason), and when the last one finished; the at-window verdict waits for both.
		private Task<string> RecoveryTask;
		private DateTime? RecoveryFinished;
		// Why the last poll returned no usable state, for the unreadable warnings and the verdict.
		private string LastPollFailure;
		private EPLMState State = EPLMState.Running;
		private DateTime StateSince;
		private DateTime? StalledSince;
		private bool bWarnedUnconfirmed;
		// The capture in flight, if any: a running one blocks the next, so there is never more than one. The owner waits on it before it files the captures.
		private Task DiagnosticsTask;
		// When the last capture was issued: a stall that began before it has had its capture, and a later stall gets one only once a window has passed.
		private DateTime? DiagnosticsIssuedAt;
		// When each state's recovery was last issued, successful or not; kept across a return to Running, so a flap back gets no second recovery until a window has passed since the last.
		private readonly Dictionary<EPLMState, DateTime> RecoveryIssuedAt = new Dictionary<EPLMState, DateTime>();

		/// <param name="InLaunchWaitSeconds">How long the owner itself waits for the application to come up; a state never read is not reported as uncovered before then.</param>
		protected PLMStallMonitor(string InAppDescription, double InWindowSeconds, double InLaunchWaitSeconds = 0)
		{
			AppDescription = InAppDescription;
			EnabledSince = DateTime.UtcNow;
			StateSince = EnabledSince;
			WindowSeconds = Math.Max(InWindowSeconds, MinimumWindowSeconds);
			NeverConfirmedGraceSeconds = Math.Max(WindowSeconds, InLaunchWaitSeconds);
			if (WindowSeconds > InWindowSeconds)
			{
				Log.Info("PLM stall window of {Configured}s for {App} is below the floor; using {Effective:0}s.", InWindowSeconds, AppDescription, WindowSeconds);
			}
		}

		/// <summary>Whether the watch acts. Off stops the polls, slows the tick and drops the stall in progress (a command already in flight finishes and its outcome is dropped); on again starts observation afresh.</summary>
		public bool IsEnabled
		{
			get { lock (StateLock) { return bEnabled; } }
			set
			{
				lock (StateLock)
				{
					if (value != bEnabled)
					{
						if (value)
						{
							RestartObservation();
						}
						// Only on a transition: Change restarts the countdown, and an owner that repeats the same setting every tick must not keep the idle tick from ever firing.
						TickTimer?.Change(value ? TickPeriodMs : IdleTickPeriodMs, value ? TickPeriodMs : IdleTickPeriodMs);
					}
					bEnabled = value;
					if (!value)
					{
						StalledSince = null;
					}
				}
			}
		}

		// Forgets what was seen before a switch-on, so nothing the owner drove while the watch was off can count. Under StateLock.
		private void RestartObservation()
		{
			EnabledSince = DateTime.UtcNow;
			bDiscardPendingPoll = PollTask != null;
			bDiscardPendingRecovery = RecoveryTask != null;
			LastConfirmed = null;
			LastConfirmedIssued = null;
			RecoveryFinished = null;
			// A recovery not yet harvested keeps its issue record until it returns, so the state it is recovering gets no second command meanwhile.
			if (RecoveryTask == null)
			{
				RecoveryIssuedAt.Clear();
			}
			LastPollFailure = null;
			State = EPLMState.Running;
			StateSince = EnabledSince;
			StalledSince = null;
			DiagnosticsIssuedAt = null; // nothing from before the switch-on holds a capture back; a capture still running blocks the next one by itself
			bWarnedUnconfirmed = false;
		}

		/// <summary>Set once the watch has ended the application; null while it runs or when it exited for another reason.</summary>
		public AppMonitorVerdict Verdict
		{
			get { lock (StateLock) { return VerdictValue; } }
		}

		/// <summary>Starts the periodic tick; a second call, or one after Stop, does nothing.</summary>
		public void Start()
		{
			lock (StateLock)
			{
				if (TickTimer == null && !bStopped)
				{
					int PeriodMs = bEnabled ? TickPeriodMs : IdleTickPeriodMs;
					TickTimer = new Timer(OnTick, null, PeriodMs, PeriodMs);
				}
			}
		}

		/// <summary>Stops the tick for good. A device command in flight runs to completion against the device and its outcome is dropped.</summary>
		public void Stop()
		{
			Timer ToDispose;
			lock (StateLock)
			{
				bStopped = true;
				ToDispose = TickTimer;
				TickTimer = null;
			}
			ToDispose?.Dispose();
		}

		/// <summary>True once the application is gone; the watch then stops itself, and the exit belongs to the process exit path.</summary>
		protected abstract bool HasAppExited { get; }

		/// <summary>
		/// One uncached device query bounded by TimeoutMs, or null with the reason in Failure when no usable state was read (the query failed or timed out, or the application is not running). Must not throw.
		/// </summary>
		protected abstract EPLMState? QueryState(int TimeoutMs, out string Failure);

		/// <summary>Issues the platform's recovery for a settled stalled state (unconstrain, resume), bounded by TimeoutMs. False if nothing was issued or the command failed; may throw at expiry.</summary>
		protected abstract bool Recover(EPLMState StalledState, int TimeoutMs);

		/// <summary>Ends the application after the verdict. Called on the tick thread with no lock held, and again every few seconds while the application still runs; false or a throw means it did not take and is logged.</summary>
		protected abstract bool Terminate();

		/// <summary>
		/// Records what the device can show about a stall, e.g. its screen, each device command bounded by TimeoutMs. Called once per stall on a task of its own; the stall's
		/// recovery waits for it for CaptureHoldSeconds at most (see Tick), so it should be one command where it can; a throw is logged. The default records nothing.
		/// </summary>
		protected virtual void CaptureDiagnostics(EPLMState StalledState, double SecondsStalled, int TimeoutMs)
		{
		}

		/// <summary>Waits up to TimeoutMs for a diagnostics capture still in flight, so the owner can file it with the other artifacts. True when none is running by then.</summary>
		public bool WaitForDiagnostics(int TimeoutMs)
		{
			Task Pending;
			lock (StateLock)
			{
				Pending = DiagnosticsTask;
			}
			// The capture task swallows its own exceptions, so Wait cannot throw for a fault.
			if (Pending != null && !Pending.Wait(TimeoutMs))
			{
				Log.Info("A PLM stall diagnostics capture for {App} is still running after {Seconds:0}s; its files may be missing from the artifacts.", AppDescription, TimeoutMs / 1000.0);
				return false;
			}
			return true;
		}

		private void OnTick(object Unused)
		{
			bool bTerminate = false;
			try
			{
				lock (StateLock)
				{
					if (bStopped)
					{
						return;
					}
					bTerminate = Tick();
					ConsecutiveTickFaults = 0;
					if (bTerminate)
					{
						bTerminateInFlight = true; // cleared only when that attempt has returned, so attempts never queue behind each other
					}
				}
			}
			catch (Exception Ex)
			{
				// An exception out of a timer callback ends the process. The first fault is reported; a run of them stops the watch, which then covers nothing and says so.
				int Faults;
				lock (StateLock)
				{
					Faults = ++ConsecutiveTickFaults;
					if (Faults >= MaxConsecutiveTickFaults)
					{
						StopUnderLock();
					}
				}
				if (Faults == 1 || Faults >= MaxConsecutiveTickFaults)
				{
					Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "PLM stall watch tick for {App} threw: {Exception}.{Stopped}", AppDescription, Ex.Message, Faults >= MaxConsecutiveTickFaults ? " The watch is stopped." : string.Empty);
				}
			}
			if (bTerminate)
			{
				try
				{
					if (!Terminate())
					{
						Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "Ending {App} after the PLM stall verdict did not take. Retrying while it runs.", AppDescription);
					}
				}
				catch (Exception Ex)
				{
					Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "Ending {App} after the PLM stall verdict threw: {Exception}. Retrying while it runs.", AppDescription, Ex.Message);
				}
				lock (StateLock)
				{
					bTerminateInFlight = false;
					LastTerminateFinished = DateTime.UtcNow;
				}
			}
		}

		private void StopUnderLock()
		{
			bStopped = true;
			TickTimer?.Dispose();
			TickTimer = null;
		}

		// The window rules; true means the application is to be ended, first at the verdict and again while it still runs. A title that is Running again starts a new stall clock. A recovery is issued
		// at most once per state in any window-long span, on a freshly confirmed state only, with half the window to take effect; the verdict comes at the window, or by 1.5x of it when a recovery or an unreadable state defers it.
		private bool Tick()
		{
			if (HasAppExited)
			{
				StopUnderLock();
				return false;
			}
			DateTime Now = DateTime.UtcNow;
			// Switched off: the owner drives the application itself, so no polls and no clock.
			if (!bEnabled)
			{
				StalledSince = null;
				return false;
			}
			// After the verdict only the terminate remains; a failed attempt is repeated after a poll interval, never two at once.
			if (VerdictValue != null)
			{
				return !bTerminateInFlight && (!LastTerminateFinished.HasValue || (Now - LastTerminateFinished.Value).TotalSeconds >= PollIntervalSeconds);
			}

			double HalfWindowSeconds = WindowSeconds / 2.0;
			double HardLimitSeconds = WindowSeconds * 1.5;
			// Confirmed means a poll answered within the floor span, so one timed-out query does not read as silence.
			double ConfirmedWithinSeconds = MinimumWindowSeconds;

			// Harvest a finished poll; issue the next one no more often than PollIntervalSeconds.
			if (PollTask != null && PollTask.IsCompleted)
			{
				(EPLMState? State, string Failure) Polled;
				if (PollTask.Status == TaskStatus.RanToCompletion)
				{
					Polled = PollTask.Result;
				}
				else
				{
					// QueryState must not throw; one that did is read as no usable state rather than rethrown here, and the latched unreadable-state warning carries its message.
					string Fault = PollTask.Exception?.GetBaseException().Message ?? PollTask.Status.ToString();
					Log.Verbose("PLM state poll for {App} did not complete: {Fault}", AppDescription, Fault);
					Polled = (null, "the poll threw: " + Fault);
				}
				PollTask = null;
				if (bDiscardPendingPoll)
				{
					bDiscardPendingPoll = false;
					Polled = (null, null); // issued before the last switch-on; its answer belongs to what the owner was driving then
				}
				LastPollFailure = Polled.Failure;
				if (Polled.State.HasValue)
				{
					LastConfirmed = Now;
					LastConfirmedIssued = PollIssued;
					bWarnedUnconfirmed = false;
					if (Polled.State.Value != State)
					{
						State = Polled.State.Value;
						StateSince = PollIssued;
					}
				}
			}
			// A finished recovery is noted before this tick's poll is issued, so that poll counts as observed after it.
			if (RecoveryTask != null && RecoveryTask.IsCompleted)
			{
				string RecoveryFailure = RecoveryTask.Result;
				if (bDiscardPendingRecovery)
				{
					// The command from before the switch-on has returned, so its issue record has done its job and the new observation starts afresh.
					bDiscardPendingRecovery = false;
					RecoveryIssuedAt.Clear();
				}
				else if (RecoveryFailure != null)
				{
					Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "{App}: {Failure}.", AppDescription, RecoveryFailure);
				}
				RecoveryTask = null;
				RecoveryFinished = Now;
			}
			if (PollTask == null && (Now - PollIssued).TotalSeconds >= PollIntervalSeconds)
			{
				PollIssued = Now;
				PollTask = Task.Run(() =>
				{
					EPLMState? Queried = QueryState(DeviceCommandTimeoutMs, out string Failure);
					return (Queried, Failure);
				});
			}

			// Past the confirmation span, warn once per unreadable stretch. A title never confirmed may still be launching, so it gets the launch grace first.
			double SecondsUnconfirmed = (Now - (LastConfirmed ?? EnabledSince)).TotalSeconds;
			bool bStateConfirmed = LastConfirmed.HasValue && SecondsUnconfirmed <= ConfirmedWithinSeconds;
			double WarnUnconfirmedAfterSeconds = LastConfirmed.HasValue ? ConfirmedWithinSeconds : NeverConfirmedGraceSeconds;
			// Reason text for the unreadable warnings and the verdict: an overdue poll, else the last poll's failure.
			string Reason()
			{
				double PollOutSeconds = PollTask != null ? (Now - PollIssued).TotalSeconds : 0;
				return PollOutSeconds > DeviceCommandTimeoutMs / 1000.0 ? $"a poll issued {PollOutSeconds:0}s ago has not returned" : (LastPollFailure ?? "no failure recorded");
			}
			if (SecondsUnconfirmed > WarnUnconfirmedAfterSeconds && !bWarnedUnconfirmed)
			{
				bWarnedUnconfirmed = true;
				if (LastConfirmed.HasValue)
				{
					Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "PLM state of {App} has not been readable for {UnconfirmedSeconds:0}s ({Failure}); it was last confirmed {State}. No recovery until a poll succeeds.", AppDescription, SecondsUnconfirmed, Reason(), State);
				}
				else
				{
					Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "PLM state of {App} has not been readable for {UnconfirmedSeconds:0}s ({Failure}); the stall watch has no coverage for it until a poll succeeds.", AppDescription, SecondsUnconfirmed, Reason());
				}
			}

			if (State == EPLMState.Running)
			{
				StalledSince = null;
				return false;
			}

			// The stall clock starts at the first stalled state and runs across later transitions.
			if (!StalledSince.HasValue)
			{
				StalledSince = StateSince;
			}

			double SecondsStalled = (Now - StalledSince.Value).TotalSeconds;
			double SecondsInState = (Now - StateSince).TotalSeconds;

			// Past the half window, recover a state confirmed within the last two poll intervals, one command at a time and only while a prompt poll could still answer before the hard limit.
			// Suspending is transitional: a recovery becomes eligible only once the title has settled into Suspended.
			bool bRecentlyConfirmed = LastConfirmed.HasValue && (Now - LastConfirmed.Value).TotalSeconds <= 2 * PollIntervalSeconds;
			bool bPollCanStillAnswer = SecondsStalled + DeviceCommandTimeoutMs / 1000.0 + PollIntervalSeconds <= HardLimitSeconds;
			bool bRecoveryAllowed = !RecoveryIssuedAt.TryGetValue(State, out DateTime IssuedAt) || (Now - IssuedAt).TotalSeconds > WindowSeconds;

			// The device records what it can show about the title once a second poll, issued a full interval into the stall, has confirmed it: one capture per stall, and a later stall
			// gets one only after a window, as with recoveries; none past the window, where the verdict ends the title. On a task of its own, so a slow capture holds the tick
			// not at all and the recovery for CaptureHoldSeconds at most; the owner files it with the artifacts. The recovery of this stall waits that long for the capture to
			// return, so what the device showed is on file before the recovery can change it. A stall still sees its recovery first when the capture outlasts its hold, when the
			// hold would leave the recovery no time (a stall confirmed late in a short window), or when the recovery gate opens before this one does: a later stall held back by
			// the window rule, or stalled polls slow enough that the half window passes before the second has answered.
			bool bStallConfirmedAgain = LastConfirmedIssued.HasValue && (LastConfirmedIssued.Value - StalledSince.Value).TotalSeconds >= DiagnosticsAfterStalledSeconds;
			bool bDiagnosticsAllowed = (DiagnosticsTask == null || DiagnosticsTask.IsCompleted)
				&& (!DiagnosticsIssuedAt.HasValue || (StalledSince.Value > DiagnosticsIssuedAt.Value && (Now - DiagnosticsIssuedAt.Value).TotalSeconds >= WindowSeconds));
			if (bRecentlyConfirmed && bStallConfirmedAgain && bDiagnosticsAllowed && SecondsStalled <= WindowSeconds)
			{
				DiagnosticsIssuedAt = Now;
				EPLMState StalledState = State;
				double StalledForCapture = SecondsStalled;
				DiagnosticsTask = Task.Run(() =>
				{
					try
					{
						CaptureDiagnostics(StalledState, StalledForCapture, DeviceCommandTimeoutMs);
					}
					catch (Exception Ex)
					{
						Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "PLM stall diagnostics for {App} threw: {Exception}", AppDescription, Ex.Message);
					}
				});
			}
			// This stall's capture holds the recovery back while it runs, for CaptureHoldSeconds after its issue at most, and only when the end of that hold still leaves the
			// recovery at least one full tick before its last chance (the hard limit less its own command-and-poll margin), so a hold can delay a recovery but never cost it;
			// an older stall's capture holds nothing.
			bool bCapturePending = DiagnosticsTask != null && !DiagnosticsTask.IsCompleted && DiagnosticsIssuedAt.HasValue && DiagnosticsIssuedAt.Value >= StalledSince.Value
				&& (Now - DiagnosticsIssuedAt.Value).TotalSeconds <= CaptureHoldSeconds
				&& (DiagnosticsIssuedAt.Value - StalledSince.Value).TotalSeconds + CaptureHoldSeconds + TicksReservedAfterHoldSeconds + DeviceCommandTimeoutMs / 1000.0 + PollIntervalSeconds <= HardLimitSeconds;
			if (bRecentlyConfirmed && SecondsStalled > HalfWindowSeconds && bPollCanStillAnswer && State != EPLMState.Suspending && bRecoveryAllowed && RecoveryTask == null && !bCapturePending)
			{
				Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "{App} has been out of the Running PLM state for {Seconds:0}s ({State} since first seen {StateSeconds:0}s ago). Attempting recovery before giving up.", AppDescription, SecondsStalled, State, SecondsInState);
				RecoveryIssuedAt[State] = Now;
				RecoveryFinished = null;
				RecoveryTask = RunRecovery(State);
			}

			// A recovery gets half the window to show, and the verdict then needs a state observed after it finished.
			// A confirmed state with nothing pending ends the application at the window; the hard limit ends it regardless.
			bool bRecoveryPending = RecoveryTask != null
				|| (RecoveryFinished.HasValue && !(LastConfirmedIssued >= RecoveryFinished)) // written so a null LastConfirmedIssued reads as pending; >= since the finish is noted before this tick's poll is issued
				|| RecoveryIssuedAt.Values.Any(At => At >= StalledSince.Value && (Now - At).TotalSeconds < HalfWindowSeconds); // this stall's recoveries only
			bool bVerdictDue = SecondsStalled > HardLimitSeconds
				|| (bStateConfirmed && SecondsStalled > WindowSeconds && !bRecoveryPending);
			if (bVerdictDue)
			{
				// Suspending and Suspended both report DeviceSuspended; the summary carries the exact state.
				string Summary = $"{AppDescription} has been out of the Running PLM state for {SecondsStalled:0}s: {State} since first seen {SecondsInState:0}s ago, last confirmed {SecondsUnconfirmed:0}s ago ({(bStateConfirmed ? "still confirmed" : Reason())})";
				VerdictValue = new AppMonitorVerdict(Summary, State == EPLMState.Constrained ? Horde.GauntletHordeStepMessage.DeviceConstrained : Horde.GauntletHordeStepMessage.DeviceSuspended);
				Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "{Summary}. Ending the application.", Summary);
				return true;
			}
			return false;
		}

		// Recovery may block on the device: run it off the tick and hand back null or the reason it failed, so a throw is reported at harvest instead of being lost as an unobserved task exception.
		private Task<string> RunRecovery(EPLMState StalledState)
		{
			return Task.Run(() =>
			{
				try
				{
					return Recover(StalledState, DeviceCommandTimeoutMs) ? null : $"recovery from PLM state {StalledState} did not succeed";
				}
				catch (Exception Ex)
				{
					return $"recovery from PLM state {StalledState} threw: {Ex.Message}";
				}
			});
		}
	}
}
