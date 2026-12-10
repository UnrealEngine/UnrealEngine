# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Enum used to describe why a playable stopped.")
@available{MinUploadedAtFNVersion := 4300}
playable_stop_reason<public> := enum<open>:
    @doc("Stopped because Stop() was called.")
    Explicit
    @doc("Stopped when naturally finished.")
    Finished

@doc("This interface describes any abstract playable object in Verse that has Play/Pause/Resume/Stop semantics")
@experimental
@available{MinUploadedAtFNVersion := 4300}
@cpp_name("verse::playable")
playable<public><native> := interface:

    @doc("Begin updating from the starting state. Subsequent calls to Play() should restart.")
    Play<public>():void


    @doc("Pause updating. Calling Pause() when IsPaused = true should do nothing.")
    Pause<public>():void


    @doc("Resume updating. Calling Resume() when IsPaused = false should do nothing.")
    Resume<public>():void


    @doc("Pause, and reset to the initial state.\n{
        }Should pass the `Explicit` reason to the `StopEvent`.\n{
        }Should do nothing if `not IsPlaying`.")
    Stop<public>():void


    @doc("Indicates whether this playable is currently playing.")
    var<protected> IsPlaying<public>:logic = false


    @doc("Indicates whether this playable is currently paused.")
    var<protected> IsPaused<public>:logic = false

    @doc("Internal event used to signal when this playable has begun playing")
    SignalablePlayEvent<protected><final> : event() = event(){}

    @doc("Internal event used to signal when this playable has been paused")
    SignalablePauseEvent<protected><final> : event() = event(){}

    @doc("Internal event used to signal when this playable has been resumed")
    SignalableResumeEvent<protected><final> : event() = event(){}

    @doc("Internal event used to signal when this playable has been stopped")
    SignalableStopEvent<protected><final> : event(playable_stop_reason) = event(playable_stop_reason){}


    @doc("Called after the playable transitions from `not IsPlaying` to `IsPlaying`.")
    PlayEvent<public><final> : listenable() = MakeProxyListenable(SignalablePlayEvent)

    @doc("Called after the playable transitions from `not IsPaused` to `IsPaused`.")
    PauseEvent<public><final> : listenable() = MakeProxyListenable(SignalablePauseEvent)

    @doc("Called after the playable transitions from `IsPaused` to `not IsPaused`.")
    ResumeEvent<public><final> : listenable() = MakeProxyListenable(SignalableResumeEvent)

    @doc("Called when updating when the playable has finished or `Stop` has been called.\n{
        }Supplies a reason for stopping, such as \"finished\" or \"stopped explicitly\".")
    StopEvent<public><final> : listenable(playable_stop_reason) = MakeProxyListenable(SignalableStopEvent)
