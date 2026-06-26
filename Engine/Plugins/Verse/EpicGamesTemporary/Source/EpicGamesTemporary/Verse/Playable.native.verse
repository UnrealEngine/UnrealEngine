# Copyright Epic Games, Inc. All Rights Reserved.

# Interface used to define common interaction behaviors across objects that can animate or simulate
@experimental
playable<epic_internal> := interface<epic_internal>():
   
    # Start the simulation/animation of this object.
    # Note that subsequent calls to Play will have no effect once it has been called once until either Pause or Stop has been called.
    # If Paused, Play will resume the playable.
    # It is often desirable to have multiple "triggers" of a playable object. Each implementer will be
    # responsible for providing their own API for specifying this trigger.
    @experimental
    Play<public>():void

    # Pause will cause the class instance to freeze the playable at the current frame. The instance may resume
    # activity when Start is subsequently invoked.
    @experimental
    Pause<public>():void

    # Tell the client to wind down the playable by BlendOutTime.
    # Calling Stop should effectively clear the state of the playable once BlendOutTime has elapsed. Subsequent calls to Play will start fresh. If Play is called *before* BlendOutTime, it is up to the implementer to decide what to do, but it is suggested that hard cuts are to be avoided and smooth blends into the new play are desired.
    @experimental
    Stop<public>(?BlendOutTime:float = 0.0):void

    # Succeeds if duration is a finite constant.
    @experimental
    GetDuration<public>()<decides>:float

    # Succeeds if we allow observing when it's done and occurs when the simulation/animation is allowed to play to its natural duration. If Stopped or Paused, this event will not fire. Note that technically the playable will still be Playing until Stop is called.
    @experimental
    GetOnFinishedEvent<public>()<decides><reads>:listenable()

    # Once the simulation/animation has had Stop called and the BlendOutTime has been satisfied, this event is invoked. 
    @experimental
    GetOnStoppedEvent<public>():listenable()

    # Once the simulation/animation has had Play called, this event is invoked. 
    @experimental
    GetOnPlayedEvent<public>():listenable()

    # Once the simulation/animation has had Play with a subsequent Pause, this event is invoked. 
    @experimental
    GetOnPausedEvent<public>():listenable()