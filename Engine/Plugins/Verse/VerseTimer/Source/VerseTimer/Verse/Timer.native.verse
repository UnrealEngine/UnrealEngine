# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Concurrency }


@experimental
@available{MinUploadedAtFNVersion := 4410}
@doc("Defines the positional semantics of a time value passed to `timer.MakeSecondsEvent` or `timer.MakeIntervalEvent`. {
      }Positive values defined from the start or the end of the timer always lie inside its range regardless of Start/End ordering, {
      }and move relative to `StartSeconds` or `EndSeconds` if they change while the timer is playing.")
timer_event_anchor<public> := enum:

    @doc("An absolute, constant value. For instance, in a timer that runs from 10.0 -> 20.0, a value of 15.0 is half way.")
    Absolute

    @doc("Defines a number of seconds into the timer's range from its `StartSeconds` toward `EndSeconds`.\n{
         }The value moves with `StartSeconds` if `StartSeconds` is changed.\n{
         }For example, a value of 5.0 on a timer that runs from 20.0 -> 0.0 will be hit after the first 5 seconds, with a timer.GetSeconds() value of 15.0")
    FromTimerStart

    @doc("Defines a number of seconds into the timer's range from its `EndSeconds` toward `StartSeconds`.\n{
         }The value moves with `StartSeconds` if `StartSeconds` is changed.\n{
         }For example, a value of 5.0 on a timer that runs from 20.0 -> 0.0 will be hit after the first 5 seconds, with a timer.GetSeconds() value of 15.0")
    FromTimerEnd

@experimental
@available{MinUploadedAtFNVersion := 4410}
@doc("Represents an event that is created through either `timer.MakeSecondsEvent` or `timer.MakeIntervalEvent`, to be triggered when the requisite time is reached.{
     }Such events provide the precise time of the timer (synchronized with `timer.GetSeconds()` at the point of `Signal`), and are both `cancelable` and `listenable`.\n{
     }Cancelling stops further signals. Events remain registered with a timer until canceled, even after a timer is stopped.")
timer_event<public> := class<internal><abstract>(cancelable, event(float)):

    @doc("Stop this event from being signaled any more.")
    Cancel<override>()<transacts>:void=
        set IsCanceled = true

    # Internal flag that tells us we have been canceled
    var IsCanceled<internal>:logic = false

    # Compute the time within the inclusive range `WindowMin` -> `WindowMax` at which this event should next be signaled,
    # which is the earliest such time when `Direction` is 1.0 and the latest when it is -1.0.
    # Fails when nothing is due, including when the range is empty.
    GetClosestTimeWithinWindow<internal>(Timer:timer, WindowMin:float, WindowMax:float, Direction:float)<reads><decides>:float



# Pairing of a seconds value and an anchor for internal storage
@experimental
@available{MinUploadedAtFNVersion := 4410}
timer_event_time<internal> := struct:
    Seconds:float
    Anchor:timer_event_anchor

# Convert a time that might be anchored to the start/end of a timer, to an absolute seconds value
@experimental
@available{MinUploadedAtFNVersion := 4410}
(Time: timer_event_time).ToAbsoluteSeconds<internal>(StartSeconds:float, EndSeconds:float)<reads>:float=
    Sign := if (EndSeconds >= StartSeconds) { 1.0 } else { -1.0 }
    case (Time.Anchor):
        timer_event_anchor.Absolute       => Time.Seconds
        timer_event_anchor.FromTimerStart => StartSeconds + Sign * Time.Seconds
        timer_event_anchor.FromTimerEnd   => EndSeconds   - Sign * Time.Seconds

# A timer event that is signaled at a single point in time
@experimental
@available{MinUploadedAtFNVersion := 4410}
timer_seconds_event<internal> := class<internal>(timer_event):

    # The time this event should be signaled
    Time<internal>:timer_event_time

    GetClosestTimeWithinWindow<override>(Timer:timer, WindowMin:float, WindowMax:float, Direction:float)<reads><decides>:float=
        # If this was canceled in between calls to SignalEventsForDeltaTime, just ignore it
        not IsCanceled?
        Seconds := Time.ToAbsoluteSeconds(Timer.StartSeconds, Timer.EndSeconds)
        Seconds.IsFinite[]
        Seconds >= WindowMin
        Seconds <= WindowMax
        Seconds

# A timer event that is repeatedly signaled at a defined interval within a range, starting at BeginTime
# A `BeginTime` of +/-Inf will define the origin of the interval around 0.0
@experimental
@available{MinUploadedAtFNVersion := 4410}
timer_interval_event<internal> := class<internal>(timer_event):

    # The bound of the range that `Interval` should start at. +/-Inf implies the interval origin is 0.0.
    BeginTime<internal>:timer_event_time

    # The end of the effective range. Can be either >= or <=BeginTime, and +/-Inf
    EndTime<internal>:timer_event_time

    # The interval at which to trigger the event. For example, 1.0 = every 1 second starting at BeginTime in the direction of EndTime
    Interval<internal>:float

    GetClosestTimeWithinWindow<override>(Timer:timer, WindowMin:float, WindowMax:float, Direction:float)<reads><decides>:float=
        # If this was canceled in between calls to SignalEventsForDeltaTime, just ignore it
        not IsCanceled?
        Interval > 0.0
        Interval.IsFinite[]

        Begin := BeginTime.ToAbsoluteSeconds(Timer.StartSeconds, Timer.EndSeconds)
        End   := EndTime.ToAbsoluteSeconds(Timer.StartSeconds, Timer.EndSeconds)

        not (Begin = NaN)
        not (End = NaN)

        # The series is Origin + J * Interval for every whole J that lies between `Begin` and `End`.
        Origin := if (Begin.IsFinite[]) { Begin } else { 0.0 }

        # Only the part of the series inside the range can be signaled.
        Lower := Max(WindowMin, Min(Begin, End))
        Upper := Min(WindowMax, Max(Begin, End))
        Lower <= Upper

        # Start the search at the end of the range that the timer is moving away from.
        Step := if (Direction > 0.0) { 1 } else { -1 }
        X := ((if (Step > 0) { Lower } else { Upper }) - Origin) / Interval
        Estimate:int = if (Step > 0) { Ceil[X] } else { Floor[X] }

        # Rounding can leave the estimate one off, so its neighbours are tried too, in the order of motion.
        Due := first (J : array{Estimate - Step, Estimate, Estimate + Step}, F := Origin + J * Interval, F.IsFinite[], F >= Lower, F <= Upper):
            F
        # The first match is the next time that needs triggering that sits within the window; fails if there is none
        Due

@experimental
@available{MinUploadedAtFNVersion := 4300}
@doc("A `playable` timer whose seconds advance from `StartSeconds` toward `EndSeconds`, driven by a `ReferenceClock`, and scaled by `PlayRate`.\n{
     }Example usage:\n{
     }  `TenSecondCountdown := timer\{ ReferenceClock:= SecondsSinceEpochClock, StartSeconds := 10.0, EndSeconds := 0.0 \}`\n{
     }  `OneMinuteTimer := timer\{ ReferenceClock:= SecondsSinceEpochClock, EndSeconds := 60.0 \}")
timer<public> := class(clock, playable):

    @doc("The clock from which to derive this timer's seconds.")
    @editable
    ReferenceClock<public>:clock


    @doc("A scaler applied to each delta-time of the reference clock, each time this timer updates.\n{
         }For example, 0.5 plays at half speed. 2.0 plays at double speed.\n{
         }A positive `PlayRate` progresses the timer toward `EndSeconds`.\n{
         }A negative `PlayRate` progresses the timer away from `EndSeconds`.\n{
         }`Inf` causes the timer to stop at `EndSeconds`.\n{
         }`-Inf` causes the timer to run indefinitely with a `GetSeconds()` of either `-Inf` (when `EndSeconds >= StartSeconds`), or `Inf` (when `EndSeconds < StartSeconds`).\n{
         }`NaN` will yield no valid updates until set to a number again. If set to a number after being `NaN`, the timer will resume as if it were paused while it was `NaN`.")
    @editable
    var PlayRate<public>:float = 1.0


    @doc("The initial, or starting time this timer should start at.\n{
         }The timer does not stop when the clock's `GetSeconds` eclipses this value.\n{
         }A negative value is supported.\n{
         }`Inf` will update, but will never progress unless explicitly changed to a finite time.\n{
         }`NaN` will yield no valid updates until set to a number again. If set to a number after being `NaN`, the timer will resume as if it were paused while it was `NaN`.")
    @editable
    var StartSeconds<public>:float = 0.0


    @doc("When the timer's `GetSeconds()` eclipses this value, the timer stops.\n{
         }A negative value is supported.\n{
         }A timer with a non-finite value (`Inf` or `-Inf`) cannot be completed naturally.\n{
         }`NaN` will yield no valid updates until set to a number again. If set to a number after being `NaN`, the timer will resume as if it were paused while it was `NaN`.")
    @editable
    var EndSeconds<public>:float = Inf


    @doc("Internal seconds counter, false by default until we start playing")
    var<private> Seconds:?float = false
    @doc("Reference seconds that came from the clock last time this timer was updated")
    var<private> ReferenceSeconds:?float = false
    @doc("Coroutine task that is ticking this timer")
    var<private> UpdateTask:?task(void) = false
    @doc("Incremented whenever the timer is played or stopped. Cancelling `UpdateTask` is asynchronous,{
         }so an outgoing update loop can still run after it has been superseded; comparing generations{
         }tells it to leave the timer alone.")
    var<private> Generation:int = 0
    # Events made with `MakeSecondsEvent` and `MakeIntervalEvent`. IsCanceled ones are skipped, and removed at the start
    # of the next update so that an update never loses its place in the array.
    @experimental
    @available{MinUploadedAtFNVersion := 4410}
    var<private> Events:[]timer_event = array{}
    # Optional time from which to continue triggering events since last update - always inclusive when not false
    var<private> EventContinuationSeconds:?float = false


    # Archetype construction to begin playing
    block:
        # Disabled for now, since spawn is no_rollback
        # if (IsPlaying?):
        #     NewTask := spawn{ UpdateLoop(Generation) }
        #     set UpdateTask = option{ NewTask }

    @doc("Sets the timer's position.")
    SetSeconds<public>(NewSeconds:float):void=
        # If setting time to anything other than the current time, reset EventContinuationSeconds
        #    so that NewSeconds is included in any future event processing
        if (Seconds? <> NewSeconds):
            set EventContinuationSeconds = false
        set Seconds = option{NewSeconds}

    @doc("Makes a new event that is signaled when this timer passes `Time`, with `GetSeconds()` exactly {
         }`Time` while it is signaled. Such events can be signalled multiple times if the timer is restarted, {
         }or a `SetSeconds` call puts the time back again. Events are Signaled regardless of timer direction. {
         }`SetSeconds` skips the events it jumps over, and signals the time it lands on at the next update.")
    @experimental
    @available{MinUploadedAtFNVersion := 4410}
    MakeSecondsEvent<public>(Time:float)<transacts>:timer_event=
        MakeSecondsEvent(Time, timer_event_anchor.Absolute)

    @doc("See `MakeSecondsEvent`, but this overload allows the time to be anchored to the timer's start or end seconds. {
         }When anchored, `Time` becomes relative to the anchor and will move dynamically with it if the anchor changes. {
         }Positive values for `Time` will define an offset into the timer's range regardless of timer direction or anchor.{
         }For example: MakeSecondsEvent(5.0, timer_event_anchor.FromTimerStart) makes an event that will always Signal after {
         }the first 5 seconds, even for a timer of `\{StartSeconds:=60.0, EndSeconds:=0.0\}")
    @experimental
    @available{MinUploadedAtFNVersion := 4410}
    MakeSecondsEvent<public>(Time:float, Anchor:timer_event_anchor)<transacts>:timer_event=
        Event := timer_seconds_event{Time := timer_event_time{Seconds := Time, Anchor := Anchor}}
        set Events += array{Event}
        Event

    @doc("Makes a new event that is signaled at a regular `Interval` seconds interval, starting at `BeginTime` {
         }and ending at `EndTime`. This timer's `GetSeconds()` will report precisely when the event is signaled.\n{
         }`BeginTime` and `EndTime` are measured from their respective anchors, where positive values define an offset into {
         }the timer's range (the same as `MakeSecondsEvent`). If `EndTime` < `BeginTime`, the interval is defined starting at `BeginTime` {
         }the backwards every `Interval` seconds until `EndTime`. If `BeginTime` is infinite the times are instead the multiples of `Interval`, around 0.0. {
         }For example, an interval for the last 3 seconds of any timer, use: {
         }  MakeIntervalEvent(?Interval:=1.0,\n{
         }    ?BeginTime:=3.0, ?BeginAnchor:=timer_event_anchor.FromTimerEnd,\n{
         }    ?EndTime:=0.0, ?EndAnchor:=timer_event_anchor.FromTimerEnd)\n{
         }Nothing is signaled if `Interval` is negative or infinite, or if any parameter is NaN.")
    @experimental
    @available{MinUploadedAtFNVersion := 4410}
    MakeIntervalEvent<public>(?Interval:float, ?BeginTime:float = -Inf, ?BeginAnchor:timer_event_anchor = timer_event_anchor.Absolute, ?EndTime:float = Inf, ?EndAnchor:timer_event_anchor = timer_event_anchor.Absolute)<transacts>:timer_event=
        Event := timer_interval_event{BeginTime := timer_event_time{Seconds := BeginTime, Anchor := BeginAnchor}, EndTime := timer_event_time{Seconds := EndTime, Anchor := EndAnchor}, Interval := Interval}
        set Events += array{Event}
        Event


    # Calls every event whose time lies in the closed interval defined by`From` -> `To`, in order of `From` to `To`.
    # Equal event times are signaled in registration order, with `Seconds` set to each time in turn.
    # Events are read from `Events` each time, so newly registered events are processed for every iteration.
    # Where an event handler results in `SetSeconds` being caled, this loop will restart from the new time.
    # A handler that plays or stops the timer ends the loop entirely since it will be re-run with a new Generation.
    SignalEventsForDeltaTime<internal>(From:float, To:float, ThisGeneration:int):void=
        Direction := if (To >= From) { 1.0 } else { -1.0 }

        # IsCanceled events are only removed here, not when they are canceled, since a handler can cancel events while this loop walks them
        set Events = for (Event : Events, not Event.IsCanceled?):
            Event

        # The range of times that are still to be signaled. The edge that the timer is moving away from advances as
        # events are signaled, so an empty range means this update has nothing left to do.
        var WindowMin:float = Min(From, To)
        var WindowMax:float = Max(From, To)

        # Loop over all valid events within the window
        loop:
            # If something stopped/started this timer while triggering events, this code is now irrelevant
            if (Generation <> ThisGeneration):
                break

            # Gather the events due next, which are all those tied for the closest time in the window.
            # Events registered by the handlers below are not part of this batch. One for a later time is picked up
            # by the next iteration, but one for exactly this time is missed.
            var NextTime : ?float = false
            var Due : []timer_event = array{}
            for (Event : Events, EventTime := Event.GetClosestTimeWithinWindow[Self, WindowMin, WindowMax, Direction]):
                if (Best := NextTime?, EventTime = Best):
                    set Due += array{Event}
                else if (not NextTime? or Direction * EventTime < Direction * NextTime?):
                    set NextTime = option{ EventTime }
                    set Due = array{Event}

            if (ScheduledTime := NextTime?):
                var LastSignal:?float = false

                # An event canceled by an earlier handler in the batch is skipped, and a handler that stops or restarts the timer ends the batch
                for (Event : Due, Generation = ThisGeneration, not Event.IsCanceled?):
                    set Seconds = option{ScheduledTime}
                    Event.Signal(ScheduledTime)
                    if (Generation = ThisGeneration, Current := Seconds?, Current <> ScheduledTime):
                        set LastSignal = option{Current}

                if (Generation <> ThisGeneration):
                    break

                # Whatever was signaled, or wherever a handler moved the timer to, is passed
                Passed := LastSignal? or ScheduledTime
                if (Direction > 0.0):
                    set WindowMin = NextAfter(Passed, Inf)
                else:
                    set WindowMax = NextAfter(Passed, -Inf)
            else:
                break

        # A handler that jumped beyond `To` leaves the timer where it put it.
        if (Generation = ThisGeneration, Direction * ((Seconds? or To) - To) <= 0.0):
            set Seconds = option{To}

    UpdateLoop<internal>(ThisGeneration:int)<suspends>:void=
        # Set initial reference seconds
        set ReferenceSeconds = option{ ReferenceClock.GetSeconds() }

        # Only a timer that reaches its EndSeconds should signal StopEvent with Finished.
        # Stopping, or being superseded by another Play() will silently terminate this loop.
        var Completed:logic = false

        # The starting position is passed once the timer has had its first chance to update, so that
        # `Play` never calls back into user code. `SetSeconds` before then skips it.
        Sleep(0.0)

        loop:
            if (not IsPlaying?):
                break

            if (Generation <> ThisGeneration):
                break

            if:
                not IsPaused?
                OldRefSeconds := ReferenceSeconds?
            then:
                # The reference clock is read once per iteration, whether or not the timer can act
                # on the time that has passed. An iteration skipped below therefore does not pay
                # that time back later, the same way `Resume` does not pay back time spent paused.
                # Note this cannot live in the condition above, whose effects are undone when a
                # later condition fails.
                NewRefSeconds := ReferenceClock.GetSeconds()
                set ReferenceSeconds = option{ NewRefSeconds }

                if:
                    ReferenceDT := NewRefSeconds - OldRefSeconds

                    # No reference time has elapsed, so there is nothing to update. Skipping also
                    # keeps the very first iteration - which always measures zero - from turning an
                    # infinite `PlayRate` into a `NaN` position.
                    ReferenceDT <> 0.0

                    # `NaN` yields no valid updates, and must leave the timer's position intact so
                    # that restoring a number resumes from where the timer had got to.
                    not (PlayRate = NaN)
                    not (StartSeconds = NaN)
                    not (EndSeconds = NaN)

                    Sign := if (EndSeconds >= StartSeconds){ 1.0 } else { -1.0 }
                    DT := ReferenceDT * PlayRate * Sign
                    Previous := Seconds? or StartSeconds
                    NewSeconds := Previous + DT
                    not (NewSeconds = NaN)
                then:

                    EventFrom := EventContinuationSeconds? or Previous

                    if (Clamped := ClampTimeToRange[NewSeconds]):
                        # A position already beyond `EndSeconds` (see `SetSeconds`) settles there
                        # without passing anything.
                        if (Sign * (Clamped - Previous) > 0.0):
                            SignalEventsForDeltaTime(EventFrom, Clamped, ThisGeneration)

                        # An event may have played or stopped the timer, in which case this run
                        # did not finish.
                        if (Generation = ThisGeneration):
                            set Seconds = option{ Clamped }
                            set IsPlaying = false
                            set Completed = true
                            set EventContinuationSeconds = false
                        break;

                    set Seconds = option{ NewSeconds }
                    if (NewSeconds <> Previous):
                        SignalEventsForDeltaTime(EventFrom, NewSeconds, ThisGeneration)

                        # Carry on past `NewSeconds`, unless an event has moved the timer, in which case
                        # `SetSeconds` has already decided where the next update starts.
                        if (Generation = ThisGeneration, GetSeconds() = NewSeconds):
                            Direction := if (NewSeconds > Previous) { Inf } else { -Inf }
                            set EventContinuationSeconds = option{ NextAfter(NewSeconds, Direction) }

            Sleep(0.0)

        if (Completed?):
            set UpdateTask = false
            SignalableStopEvent.Signal(playable_stop_reason.Finished)

    @doc("Returns the exact `EndSeconds` to settle on when `NewSeconds` has reached the end of the{
         }timer's range. Fails while the timer still has time to run, and fails always when `EndSeconds`{
         }is not finite, since such a timer cannot be completed naturally.")
    ClampTimeToRange<internal>(NewSeconds : float)<reads><decides>:float=
        EndSeconds.IsFinite[]

        if (EndSeconds >= StartSeconds):
            NewSeconds >= EndSeconds
        else:
            NewSeconds <= EndSeconds

        EndSeconds


    @doc("Returns the current position of the timer.\n{
         }If the timer is stopped or has never played, the value is `StartSeconds`.")
    GetSeconds<override><final>()<reads>:float=
        Seconds? or StartSeconds

    @available{MinUploadedAtFNVersion := 4410}
    @doc("Returns the number of seconds remaining before this timer reaches EndSeconds, accounting for play direction but not PlayRate.{
         }If GetSeconds() is beyond EndSeconds in the direction of (StartSeconds -> EndSeconds), a negative value will be returned.")
    GetRemainingSeconds<public><final>()<reads>:float=
        if (EndSeconds >= StartSeconds):
            EndSeconds - GetSeconds()
        else:
            GetSeconds() - EndSeconds

    @doc("Begin updating from the starting state. Subsequent calls to `Play()` will restart.")
    Play<override>():void=
        WasPlaying := IsPlaying

        set Generation += 1

        if (Task := UpdateTask?):
            spawn{ Task.Cancel() }
            set UpdateTask = false

        set Seconds = option{ StartSeconds }
        set EventContinuationSeconds = false
        set IsPlaying = true
        set IsPaused = false

        NewTask := spawn { UpdateLoop(Generation) }
        set UpdateTask = option{ NewTask }

        if (not WasPlaying?):
            SignalablePlayEvent.Signal()


    @doc("Pause updating. Calling `Pause()` when `IsPaused = true` does nothing.")
    Pause<override>():void=
        WasPaused := IsPaused
        set IsPaused = true
        if (not WasPaused?):
            SignalablePauseEvent.Signal()


    @doc("Resume updating. Calling `Resume()` when `IsPaused = false` does nothing.")
    Resume<override>():void=
        WasPaused := IsPaused
        set IsPaused = false
        if (WasPaused?):
            set ReferenceSeconds = option{ ReferenceClock.GetSeconds() }
            SignalableResumeEvent.Signal()


    @doc("Pause, and reset to the initial state.\n{
         }Passes the `Explicit` reason to the `StopEvent`.\n{
         }Does nothing if `not IsPlaying`.")
    Stop<override>():void=

        set Generation += 1

        if (OutstandingTask := UpdateTask?):
            spawn{ OutstandingTask.Cancel() }
            set UpdateTask = false

        if (IsPlaying?):
            set IsPlaying = false
            set Seconds = false
            set EventContinuationSeconds = false
            SignalableStopEvent.Signal(playable_stop_reason.Explicit)
