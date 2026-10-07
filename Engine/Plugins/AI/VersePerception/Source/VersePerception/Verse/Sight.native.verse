# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/SpatialMath }
using { /Verse.org/Simulation }

@doc("Sight perception data.")
@experimental
@available{MinUploadedAtFNVersion := 4300}
sight_data<public> := class<castable>:
    @doc("Perceived clarity of the entity from `0.0` (invisible) to `1.0` (fully clear).")
    Clarity<public>:float = 1.0
    @doc("Global position of the represented entity when the event was delivered.")
    Position<public>:vector3 = vector3{}
    @doc("Global position of the detector when the event was delivered.")
    DetectorPosition<public>:vector3 = vector3{}

@doc("Perception event for Sight.")
@experimental
@available{MinUploadedAtFNVersion := 4300}
sight_detection_event<public> := class(sense_detection_event):
    @doc("The `sight_emitter_component` that produced this detection.")
    Emitter<public>:sight_emitter_component
    @doc("The `sight_detector_component` that observed this detection.")
    Detector<public>:sight_detector_component
    @doc("The entity this perception attributes to.")
    DetectedEntity<override>:entity
    @doc("The detection state at event time.")
    DetectionState<override>:sense_detection_state
    @doc("Snapshot of the sight_data at event time.")
    SightData<public>:sight_data

@doc("Predicate invoked per sight_detection_event. The event is delivered to the subscriber only when the filter succeeds.")
@experimental
@available{MinUploadedAtFNVersion := 4300}
sight_filter<public> := type{_(:sight_detection_event)<decides><reads>:void}

# One receiver's subscription, plus the record of what it has been told.
@experimental
@available{MinUploadedAtFNVersion := 4300}
sight_subscription<internal> := class(sense_subscription(sight_filter)):
    # Emitters this subscription has been told Active and not yet Inactive.
    var Delivered<internal>:[sight_emitter_component]logic = map{}

@doc("Marks an entity as something that can be seen.")
@experimental
@available{MinUploadedAtFNVersion := 4300}
sight_emitter_component<native><public> := class<final_super>(component):
    @doc("Points on the entity whose visibility determines the entity's visibility.\n{
        }The entity is perceived while any of these points are visible and its transform is inside the detector's cone.\n{
        }An empty array defaults to a single point at the attached entity's transform.")
    var VisibilityPoints<public>:[]origin = array{}

    @doc("Whether this emitter is currently perceivable by sight detectors. Set to false to suppress passive detection.")
    var PassiveEmissionEnabled<public><getter(GetPassiveEmissionEnabled)><setter(SetPassiveEmissionEnabled)>:logic = external{}

    # Backing store for PassiveEmissionEnabled. The accessors above are its only writers.
    var PassiveEmissionEnabledInternal<private><native>:logic = true

    # Backing read for PassiveEmissionEnabled.
    GetPassiveEmissionEnabled<private>(:accessor)<transacts>:logic =
        PassiveEmissionEnabledInternal

    # Backing write for PassiveEmissionEnabled. Enrolment follows the flag, so a suppressed emitter leaves the sense's target set.
    SetPassiveEmissionEnabled<private>(:accessor, NewValue:logic)<transacts>:void =
        set PassiveEmissionEnabledInternal = NewValue
        # Only while in the scene. OnBeginSimulation reads the stored flag on entry.
        if (Simulating?):
            if (NewValue?):
                EnsureRegistered()
            else:
                ReleaseRegistration()

    # Whether this emitter is between begin- and end-simulation. Gates enrolment from the setter.
    var Simulating<private>:logic = false

    # Unenrols this emitter from the sight sense. Held only while enrolled.
    var Registration<private>:?cancelable = false
    # Guards re-entry into EnsureRegistered, which Subscribe and the passive-emission setter both reach.
    var Registered<private>:logic = false

    # Enrols the emitter unless emission is suppressed.
    OnBeginSimulation<override>():void =
        (super:)OnBeginSimulation()
        set Simulating = true
        if (PassiveEmissionEnabledInternal?):
            EnsureRegistered()

    # Leave no registration behind: the instance is reused if its entity re-enters the scene.
    OnEndSimulation<override>():void =
        set Simulating = false
        ReleaseRegistration()
        (super:)OnEndSimulation()

    # Whether this emitter enrols itself as a target. A stand-in for an actor, which the sense already tracks, says no.
    ParticipatesInSense<internal>()<transacts>:logic = true

    # Enrol with the sight sense if not already enrolled. Idempotent.
    EnsureRegistered<private>()<transacts>:void =
        if (not Registered?, ParticipatesInSense()?):
            # Latch only on an enrolment that took; the native side drops the call when this world has no sense.
            if (Reg := RegisterEmitter()?):
                set Registration = option{Reg}
                set Registered = true

    # Withdraw from the sight sense; detectors seeing this emitter are told the detection ended.
    ReleaseRegistration<private>()<transacts>:void =
        if (Reg := Registration?):
            Reg.Cancel()
        set Registration = false
        set Registered = false

    @doc("Returns the entity this emitter attributes perceptions to.\n{
        }Override for dynamic attribution, e.g. a held weapon attributing to its wielder.\n{
        }Defaults to the entity this emitter is attached to.")
    GetRepresentedEntity<public>()<transacts>:entity = Entity

    @doc("Returns this emitter's current sight_data, evaluated from the given detector position.")
    GetSightData<public>(DetectorPosition:vector3)<transacts>:sight_data =
        sight_data:
            Clarity          := 1.0
            Position         := GetRepresentedEntity().GetGlobalTransform().Translation
            DetectorPosition := DetectorPosition

    # VisibilityPoints, or the documented default when it is empty. Resolved on every read.
    ResolvedVisibilityPoints<private>()<transacts>:[]origin =
        if (VisibilityPoints.Length = 0):
            array{entity_origin{Entity := Entity}}
        else:
            VisibilityPoints

    # Resolve every visibility point to world space for the native trace. Never cached: an origin can follow a moving socket.
    GetVisibilityPositions<internal><native_callable>()<transacts>:[]vector3 =
        for (Point : ResolvedVisibilityPoints()):
            Point.GetTransform().Translation

    # Resolve one point for a chained trace. False if Index is out of range, as when points are re-authored mid-query.
    GetVisibilityPositionAt<internal><native_callable>(Index:int)<transacts>:?vector3 =
        # Indexes the authored list directly, so a chain step does not build the fallback array.
        if (Point := VisibilityPoints[Index]):
            option{Point.GetTransform().Translation}
        else if (VisibilityPoints.Length = 0, Index = 0):
            option{entity_origin{Entity := Entity}.GetTransform().Translation}
        else:
            false

    # Enrols this emitter with the sight sense; cancel the result to unenrol. False if the sense refused.
    RegisterEmitter<internal>()<transacts>:?cancelable =
        if (RegisterSightEmitter(Self)?):
            option{sight_emitter_registration{Emitter := Self}}
        else:
            false

@doc("Stands in for an actor seen by a detector, so the sighting can be attributed in Verse.\n{
    }Subscribers see a `sight_emitter_component`, because it is one - the actor behind it is never\n{
    }surfaced. Attached to the actor's interop entity, so `GetRepresentedEntity` already resolves to the\n{
    }right subject and `Position` already tracks the actor.")
@experimental
@available{MinUploadedAtFNVersion := 4300}
actor_sight_emitter_component<epic_internal><native> := class<final_super>(sight_emitter_component):

    # A stand-in is tracked by the sense through its actor, so it does not enrol.
    ParticipatesInSense<override>()<transacts>:logic = false

@doc("Marks an entity as something that can see.\n{
    }HalfAngle, Range, and NearClipRadius together define the sight cone, aligned along the entity's Forward axis.")
@experimental
@available{MinUploadedAtFNVersion := 4300}
sight_detector_component<native><public> := class<final_super>(component, sense_subscription_host):

    @doc("Cone half-angle in radians. Clamped between `0.0` and `pi/2`.")
    @editable
    var HalfAngle<public><native>:float

    @doc("Cone length in centimeters.")
    @editable
    var Range<public><native>:float

    @doc("Additional radians beyond HalfAngle before an Active detection transitions to Inactive.")
    @editable
    var HysteresisAngle<public><native>:float = 0.0

    @doc("Additional centimeters beyond Range before an Active detection transitions to Inactive.")
    @editable
    var HysteresisRange<public><native>:float = 0.0

    @doc("Radius in centimeters around the sensor within which emitters are not perceived.")
    @editable
    var NearClipRadius<public><native>:float = 0.0

    # Receivers of this detector's events, each with its own filter and delivery record.
    var Subscriptions<private>:[]sight_subscription = array{}
    # Monotonic source for sense_subscription.Id.
    var NextSubscriptionId<private>:int = 0
    # Sight data for each emitter currently sighted, as of its latest query. Keyed on the emitter, not on what it represents.
    var CurrentSightings<private>:[sight_emitter_component]sight_data = map{}
    # Withdraws this detector from the sight sense. Held only while it has at least one subscriber.
    var Registration<private>:?cancelable = false
    # Guards re-entry into EnsureRegistered, which every Subscribe reaches.
    var Registered<private>:logic = false
    # Whether this detector is between begin- and end-simulation. Gates enrolment from Subscribe.
    var Simulating<private>:logic = false
    # OnSightChange queues events; OnSimulate delivers them.
    Queue<private>:sense_dispatch_queue = sense_dispatch_queue{}

    # Enrols again on re-entry if subscriptions survived the scene exit.
    OnBeginSimulation<override>():void =
        (super:)OnBeginSimulation()
        set Simulating = true
        if (Subscriptions.Length > 0):
            EnsureRegistered()

    # Delivers the queued events.
    OnSimulate<override>()<suspends>:void =
        loop:
            Queue.WaitForWork()
            Queue.Drain()

    # Leave no registration, pending work or delivery record: the instance is reused if its entity returns.
    OnEndSimulation<override>():void =
        set Simulating = false
        if (Reg := Registration?):
            Reg.Cancel()
        set Registration = false
        set Registered = false
        set CurrentSightings = map{}
        Queue.Clear()
        var Reset:[]sight_subscription = array{}
        for (S : Subscriptions):
            set Reset = Reset + array{sight_subscription{Id := S.Id, Receiver := S.Receiver, Filter := S.Filter}}
        set Subscriptions = Reset
        (super:)OnEndSimulation()

    @doc("Subscribes Receiver to sight events.\n{
        }When a `sight_detection_event` from this detector passes Filter, it is sent down to Receiver.\n{
        }Cancel the returned cancelable to unsubscribe.")
    Subscribe<public>(Receiver:entity, Filter:sight_filter)<transacts>:cancelable =
        Sub := sight_subscription{Id := NextSubscriptionId, Receiver := Receiver, Filter := Filter}
        set NextSubscriptionId = NextSubscriptionId + 1
        set Subscriptions = Subscriptions + array{Sub}
        # The first subscriber is what puts this detector in front of the sense, but only while in the scene.
        if (Simulating?):
            EnsureRegistered()
        # Replays live sightings, so a subscriber joining mid-sighting sees the Active. Empty for the first.
        for (SightedEmitter -> Data : CurrentSightings):
            EnqueueEventTo(Sub, SightedEmitter, sense_detection_state.Active, Data)
        sense_cancelable{Host := Self, Id := Sub.Id}

    # Enrol with the sight sense if not already enrolled. Idempotent.
    EnsureRegistered<private>()<transacts>:void =
        if (not Registered?):
            # Latch only on an enrolment that took, or a detector that failed to enrol stays deaf; nothing retries.
            if (Reg := RegisterDetector()?):
                set Registration = option{Reg}
                set Registered = true

    # Withdraw once the last subscription has gone; the cached sightings go too, as a retained one could never be closed.
    ReleaseRegistrationIfUnused<private>()<transacts>:void =
        if (Subscriptions.Length = 0, Reg := Registration?):
            Reg.Cancel()
            set Registration = false
            set Registered = false
            set CurrentSightings = map{}

    @doc("Returns the current sight_data for the given emitter as seen by this detector.\n{
        }Fails if the detector is not currently detecting the given emitter.")
    GetCurrentSightData<public>(Emitter:sight_emitter_component)<decides><transacts>:sight_data =
        CurrentSightings[Emitter]

    # Native callback: does any subscriber's filter accept Emitter right now?
    AnySubscriberAccepts<internal><native_callable>(Emitter:sight_emitter_component, DetectorPosition:vector3)<transacts>:logic =
        var Accepts:logic = false
        if (SightEmitter := sight_emitter_component[Emitter]):
            # Asked every query, so this is where a verdict that changed for one subscriber alone is seen.
            set Accepts = RefreshSubscribers(SightEmitter, SightEmitter.GetSightData(DetectorPosition))
        Accepts

    # Bring every subscriber's delivered state into line with its own filter; returns whether any accepts, from one evaluation each.
    RefreshSubscribers<private>(SightEmitter:sight_emitter_component, Data:sight_data)<transacts>:logic =
        var Sighted:logic = false
        if (CurrentSightings[SightEmitter]):
            set Sighted = true
        # OnSightChange fires once per detection, so the cached record is refreshed here.
        if (Sighted?):
            set CurrentSightings = ConcatenateMaps(CurrentSightings, map{SightEmitter => Data})
        ActiveEvent := BuildEvent(SightEmitter, sense_detection_state.Active, Data)
        var AnyAccepts:logic = false
        for (Sub : Subscriptions):
            var FilterAccepts:logic = false
            if (Sub.Filter[ActiveEvent]):
                set FilterAccepts = true
                set AnyAccepts = true
            var Holding:logic = false
            if (Sub.Delivered[SightEmitter]?):
                set Holding = true
            var Wanted:logic = false
            if (Sighted?, FilterAccepts?):
                set Wanted = true
            if (Wanted?, not Holding?):
                set Sub.Delivered = ConcatenateMaps(Sub.Delivered, map{SightEmitter => true})
                Queue.Enqueue(Sub.Receiver, ActiveEvent)
            if (Holding?, not Wanted?):
                var Remaining:[sight_emitter_component]logic = map{}
                for (K -> V : Sub.Delivered):
                    if (not (K = SightEmitter)):
                        set Remaining = ConcatenateMaps(Remaining, map{K => V})
                set Sub.Delivered = Remaining
                Queue.Enqueue(Sub.Receiver, BuildEvent(SightEmitter, sense_detection_state.Inactive, Data))
        AnyAccepts

    # Native callback: the sight sense has gained or lost sight of Emitter.
    OnSightChange<internal><native_callable>(Emitter:sight_emitter_component, State:sense_detection_state, DetectorPosition:vector3)<transacts>:void =
        if (SightEmitter := sight_emitter_component[Emitter]):
            Data := SightEmitter.GetSightData(DetectorPosition)
            case (State):
                sense_detection_state.Active =>
                    set CurrentSightings = ConcatenateMaps(CurrentSightings, map{SightEmitter => Data})
                sense_detection_state.Inactive =>
                    var Remaining:[sight_emitter_component]sight_data = map{}
                    for (K -> V : CurrentSightings):
                        if (not (K = SightEmitter)):
                            set Remaining = ConcatenateMaps(Remaining, map{K => V})
                    set CurrentSightings = Remaining
                _ => {}
            EnqueueEvent(SightEmitter, State, Data)

    # --- Event construction --------------------------------------------------------------
    # Assemble the event a subscriber receives, shared by delivery and the filter pre-check so both see the same event.
    BuildEvent<private>(SightEmitter:sight_emitter_component, State:sense_detection_state, Data:sight_data)<transacts>:sight_detection_event =
        sight_detection_event:
            Emitter        := SightEmitter
            Detector       := Self
            DetectedEntity := SightEmitter.GetRepresentedEntity()
            DetectionState := State
            SightData      := Data

    # Build a sight_detection_event for a transition and offer it to every subscriber.
    EnqueueEvent<private>(SightEmitter:sight_emitter_component, State:sense_detection_state, Data:sight_data)<transacts>:void =
        for (Sub : Subscriptions):
            EnqueueEventTo(Sub, SightEmitter, State, Data)

    # Offer one transition to one subscription. Inactive bypasses the filter: the filter is often why sight was lost.
    EnqueueEventTo<private>(Sub:sight_subscription, SightEmitter:sight_emitter_component, State:sense_detection_state, Data:sight_data)<transacts>:void =
        Event := BuildEvent(SightEmitter, State, Data)
        Holding := if (Sub.Delivered[SightEmitter]?) then true else false
        case (State):
            sense_detection_state.Active =>
                if (not Holding?, Sub.Filter[Event]):
                    set Sub.Delivered = ConcatenateMaps(Sub.Delivered, map{SightEmitter => true})
                    Queue.Enqueue(Sub.Receiver, Event)
            sense_detection_state.Inactive =>
                if (Holding?):
                    var Remaining:[sight_emitter_component]logic = map{}
                    for (K -> V : Sub.Delivered):
                        if (not (K = SightEmitter)):
                            set Remaining = ConcatenateMaps(Remaining, map{K => V})
                    set Sub.Delivered = Remaining
                    Queue.Enqueue(Sub.Receiver, Event)
            _ =>
                if (Sub.Filter[Event]):
                    Queue.Enqueue(Sub.Receiver, Event)

    @doc("Drop the subscription with this id. Dropping one that is already gone is a no-op.")
    RemoveSubscriptionById<override>(Id:int)<transacts>:void =
        var Remaining:[]sight_subscription = array{}
        var CancelledReceiver:?entity = false
        for (S : Subscriptions):
            if (S.Id = Id):
                set CancelledReceiver = option{S.Receiver}
            else:
                set Remaining = Remaining + array{S}
        set Subscriptions = Remaining
        # Dropped once no subscription targets this receiver: several may share one, and the queue is keyed by receiver.
        if (R := CancelledReceiver?):
            var StillSubscribed:logic = false
            for (S : Remaining):
                if (S.Receiver = R):
                    set StillSubscribed = true
            if (not StillSubscribed?):
                Queue.RemoveFor(R)
        # On the last subscriber the detector leaves the sense.
        ReleaseRegistrationIfUnused()

    # Enrols this detector with the sight sense; cancel the result to unenrol. False if the sense refused.
    RegisterDetector<internal>()<transacts>:?cancelable =
        if (RegisterSightDetector(Self)?):
            option{sight_detector_registration{Detector := Self}}
        else:
            false


# Handle returned from `sight_emitter_component.RegisterEmitter`. Cancelling unregisters the emitter.
@experimental
@available{MinUploadedAtFNVersion := 4300}
sight_emitter_registration<internal> := class(cancelable):
    # The emitter this handle unregisters.
    Emitter<internal>:sight_emitter_component
    # Cleared by the first Cancel so unregistration happens once.
    var Active<private>:logic = true

    # Unregisters the emitter.
    Cancel<override>()<transacts>:void =
        if (Active?):
            set Active = false
            UnregisterSightEmitter(Emitter)

# Handle returned from `sight_detector_component.RegisterDetector`. Cancelling unregisters the detector.
@experimental
@available{MinUploadedAtFNVersion := 4300}
sight_detector_registration<internal> := class(cancelable):
    # The detector this handle unregisters.
    Detector<internal>:sight_detector_component
    # Cleared by the first Cancel so unregistration happens once.
    var Active<private>:logic = true

    # Unregisters the detector.
    Cancel<override>()<transacts>:void =
        if (Active?):
            set Active = false
            UnregisterSightDetector(Detector)

# Add this emitter to the sight sense as a perceivable target. Called by `sight_emitter_component.RegisterEmitter`.
@experimental
@available{MinUploadedAtFNVersion := 4300}
RegisterSightEmitter<native><internal>(Emitter:sight_emitter_component)<transacts>:logic

# Remove this emitter from the sight sense. Called by the emitter's registration handle on Cancel.
@experimental
@available{MinUploadedAtFNVersion := 4300}
UnregisterSightEmitter<native><internal>(Emitter:sight_emitter_component)<transacts>:void

# Add this detector to the sight sense as a listener. Called by `sight_detector_component.RegisterDetector`.
@experimental
@available{MinUploadedAtFNVersion := 4300}
RegisterSightDetector<native><internal>(Detector:sight_detector_component)<transacts>:logic

# Remove this detector from the sight sense. Called by the detector's registration handle on Cancel.
@experimental
@available{MinUploadedAtFNVersion := 4300}
UnregisterSightDetector<native><internal>(Detector:sight_detector_component)<transacts>:void

