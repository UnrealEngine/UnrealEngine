# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Concurrency }

@doc("A `playable` timer whose seconds advance from `StartSeconds` toward `EndSeconds`, driven by a `ReferenceClock`, and scaled by `PlayRate`.\n{
     }Example usage:\n{
     }  `TenSecondCountdown := timer\{ ReferenceClock:= SecondsSinceEpochClock, StartSeconds := 10.0, EndSeconds := 0.0 \}`\n{
     }  `OneMinuteTimer := timer\{ ReferenceClock:= SecondsSinceEpochClock, EndSeconds := 60.0 \}")
@experimental
@available{MinUploadedAtFNVersion := 4300}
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


    # Archetype construction to begin playing
    block:
        # Disabled for now, since spawn is no_rollback
        # if (IsPlaying?):
        #     NewTask := spawn{ UpdateLoop(Generation) }
        #     set UpdateTask = option{ NewTask }

    @doc("Sets the timer's position.")
    SetSeconds<public>(NewSeconds:float):void=
        set Seconds = option{NewSeconds}

    UpdateLoop<internal>(ThisGeneration:int)<suspends>:void=
        # Set initial reference seconds
        set ReferenceSeconds = option{ ReferenceClock.GetSeconds() }

        # Only a timer that reaches its EndSeconds should signal StopEvent with Finished.
        # Stopping, or being superseded by another Play() will silently terminate this loop.
        var Completed:logic = false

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
                    NewSeconds := (Seconds? or StartSeconds) + DT
                    not (NewSeconds = NaN)
                then:
                    if (Clamped := ClampTimeToRange[NewSeconds]):
                        set Seconds = option{ Clamped }
                        set IsPlaying = false
                        set Completed = true
                        break;

                    set Seconds = option{ NewSeconds }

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


    @doc("Begin updating from the starting state. Subsequent calls to `Play()` will restart.")
    Play<override>():void=
        WasPlaying := IsPlaying

        set Generation += 1

        if (Task := UpdateTask?):
            spawn{ Task.Cancel() }
            set UpdateTask = false

        set Seconds = option{ StartSeconds }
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
            SignalableStopEvent.Signal(playable_stop_reason.Explicit)
