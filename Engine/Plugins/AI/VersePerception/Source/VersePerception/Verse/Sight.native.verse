# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/SpatialMath }
using { /Verse.org/Simulation }

@available{MinUploadedAtFNVersion := 4310}
Perception<public> := module:
    # The sight sense is the native subsystem that performs the cone and line-of-sight tests.
    # Emitters (things that can be seen) and detectors (things that can see) register with it.
    # Active means an emitter has come into sight and Inactive means it has gone out of sight.

    @doc("Sight perception data.")
    @available{MinUploadedAtFNVersion := 4420}
    sight_data<public> := class<castable>:
        @doc("Perceived clarity of the entity from `0.0` (invisible) to `1.0` (fully clear).")
        Clarity<public>:float = 1.0
        @doc("Global position of the represented entity when the event was delivered.")
        Position<public>:vector3 = vector3{}
        @doc("Global position of the detector when the event was delivered.")
        DetectorPosition<public>:vector3 = vector3{}

    @doc("Predicate invoked per sight_detection_event. The event is delivered to the subscriber only when the filter succeeds.")
    @available{MinUploadedAtFNVersion := 4420}
    sight_filter<public> := type{_(:sight_detection_event)<decides><reads>:void}

    # One receiver's subscription to sight events, plus a record of which emitters it has already been told about.
    @available{MinUploadedAtFNVersion := 4420}
    sight_subscription<internal> := class(sense_subscription(sight_filter)):
        # The Active event sent for each emitter the subscriber believes is in sight. It is resent as the Inactive that ends the detection.
        var Delivered<internal>:[sight_emitter_component]sight_detection_event = map{}

    # Ends a delivered `sight_detection_event` when its Inactive is sent. A delivery of its Active that is still queued sees it as Active.
    @available{MinUploadedAtFNVersion := 4420}
    sight_detection_end<internal> := class(sense_event_update):
        # The event to end.
        Event<internal>:sight_detection_event
        # The `sight_data` when sight was lost.
        Data<internal>:sight_data

        Apply<override>()<transacts>:void =
            Event.SetDetectionState(sense_detection_state.Inactive)
            set Event.SightData = Data

    @doc("Marks an entity as something that can be seen.")
    @available{MinUploadedAtFNVersion := 4420}
    sight_emitter_component<native><public> := class<final_super>(component):
        @doc("Points on the entity whose visibility determines the entity's visibility.\n{
            }The entity is perceived while any of these points are visible and its transform is inside the detector's cone.\n{
            }An empty array defaults to a single point at the attached entity's transform.")
        var VisibilityPoints<public>:[]origin = array{}

        @doc("Whether this emitter is currently perceivable by sight detectors. Set to false to suppress passive detection.")
        var PassiveEmissionEnabled<public><getter(GetPassiveEmissionEnabled)><setter(SetPassiveEmissionEnabled)>:logic = external{}

        # Stores the value of PassiveEmissionEnabled. Only the getter and setter above should touch it.
        var PassiveEmissionEnabledInternal<private><native>:logic = true

        GetPassiveEmissionEnabled<private>(:accessor)<transacts>:logic =
            PassiveEmissionEnabledInternal

        # Turning emission off unregisters this emitter so detectors stop seeing it; turning it on registers it again.
        SetPassiveEmissionEnabled<private>(:accessor, NewValue:logic)<transacts>:void =
            set PassiveEmissionEnabledInternal = NewValue
            # Only change registration while in the scene. OnBeginSimulation reads the stored flag when the emitter enters.
            if (Simulating?):
                if (NewValue?):
                    EnsureRegistered()
                else:
                    ReleaseRegistration()

        # True between OnBeginSimulation and OnEndSimulation. The setter only registers the emitter while this is true.
        var Simulating<private>:logic = false

        # Handle that unregisters this emitter from the sight sense. Only set while the emitter is registered.
        var Registration<private>:?cancelable = false

        # The handle that events about this emitter use, once it has been created.
        @available{MinUploadedAtFNVersion := 4420}
        HandleCache<internal>:sight_emitter_component_handle_cache = sight_emitter_component_handle_cache{}
        # True once registered, so repeated calls to EnsureRegistered (from OnBeginSimulation and the setter) do nothing.
        var Registered<private>:logic = false

        # Registers the emitter with the sight sense, unless passive emission is switched off.
        OnBeginSimulation<override>():void =
            (super:)OnBeginSimulation()
            set Simulating = true
            if (PassiveEmissionEnabledInternal?):
                EnsureRegistered()

        # The component instance is reused if its entity re-enters the scene, so unregister here to avoid leaving a
        # stale registration. OnBeginSimulation registers again on re-entry.
        OnEndSimulation<override>():void =
            set Simulating = false
            ReleaseRegistration()
            (super:)OnEndSimulation()

        # Whether this emitter registers itself as a target with the sight sense.
        # actor_sight_emitter_component returns false, because the sight sense already tracks the actor itself.
        ParticipatesInSense<internal>()<transacts>:logic = true

        # Registers with the sight sense if not already registered, so it is safe to call repeatedly.
        EnsureRegistered<private>()<transacts>:void =
            if (not Registered?, ParticipatesInSense()?):
                # Only mark as registered if registration succeeded. The native side ignores the call when this world has no sight sense.
                if (Reg := RegisterEmitter()?):
                    set Registration = option{Reg}
                    set Registered = true

        # Unregisters this emitter from the sight sense. Detectors that can currently see it are told the detection has ended.
        ReleaseRegistration<private>()<transacts>:void =
            if (Reg := Registration?):
                Reg.Cancel()
            set Registration = false
            set Registered = false

        @doc("Returns the entity this emitter attributes perceptions to.\n{
            }Override for dynamic attribution, e.g. a held weapon attributing to its wielder.\n{
            }Defaults to the entity this emitter is attached to.")
        GetRepresentedEntity<public>()<transacts>:entity_handle = MakeEntityHandle(Entity)

        @doc("Returns this emitter's current sight_data, evaluated from the given detector position.")
        GetSightData<public>(DetectorPosition:vector3)<transacts>:sight_data =
            sight_data:
                Clarity          := 1.0
                Position         := (if (Represented := GetRepresentedEntity().GetEntity[]) then Represented else Entity).GetGlobalTransform().Translation
                DetectorPosition := DetectorPosition

        # Returns VisibilityPoints, or the documented default (one point at the entity's transform) when it is empty.
        # Evaluated on every call rather than stored.
        ResolvedVisibilityPoints<private>()<transacts>:[]origin =
            if (VisibilityPoints.Length = 0):
                array{entity_origin{Entity := Entity}}
            else:
                VisibilityPoints

        # Converts every visibility point to a world-space position for the native trace.
        # The result is never cached, because an origin can follow a moving socket.
        GetVisibilityPositions<internal><native_callable>()<transacts>:[]vector3 =
            for (Point : ResolvedVisibilityPoints()):
                Point.GetTransform().Translation

        # Converts one visibility point to a world-space position, for tracing one point at a time.
        # Returns false if Index is out of range, which can happen if the points are changed in the middle of a query.
        GetVisibilityPositionAt<internal><native_callable>(Index:int)<transacts>:?vector3 =
            # Reads the authored list directly, so each step avoids building the default array.
            if (Point := VisibilityPoints[Index]):
                option{Point.GetTransform().Translation}
            else if (VisibilityPoints.Length = 0, Index = 0):
                option{entity_origin{Entity := Entity}.GetTransform().Translation}
            else:
                false

        # Registers this emitter with the sight sense. Cancel the returned handle to unregister it.
        # Returns false if the sense refused the registration.
        RegisterEmitter<internal>()<transacts>:?cancelable =
            if (RegisterSightEmitter(Self)?):
                option{sight_emitter_registration{Emitter := Self}}
            else:
                false

    @doc("Stands in for an actor seen by a detector, so the sighting can be attributed in Verse.\n{
        }Subscribers see a `sight_emitter_component`, because it is one - the actor behind it is never\n{
        }surfaced. Attached to the actor's interop entity, so `GetRepresentedEntity` already resolves to the\n{
        }right subject and `Position` already tracks the actor.")
    @available{MinUploadedAtFNVersion := 4420}
    actor_sight_emitter_component<epic_internal><native> := class<final_super>(sight_emitter_component):

        # The sight sense already tracks the actor itself, so this emitter does not register.
        ParticipatesInSense<override>()<transacts>:logic = false

    SightHalfAngleToolTip<localizes>:message = "Cone half-angle in radians, from 0.0 to pi. For example, 0.785 is 45 degrees and 1.571 is 90 degrees, a 180-degree field of view."
    SightRangeToolTip<localizes>:message = "Cone length in centimeters. For example, 1000.0 is 10 meters."
    SightHysteresisAngleToolTip<localizes>:message = "Extra radians beyond HalfAngle that an emitter already in sight can move before it is lost."
    SightHysteresisRangeToolTip<localizes>:message = "Extra centimeters beyond Range that an emitter already in sight can move before it is lost."
    SightNearClipRadiusToolTip<localizes>:message = "Radius in centimeters around the detector within which emitters are not perceived."

    @doc("Marks an entity as something that can see.\n{
        }HalfAngle, Range, and NearClipRadius together define the sight cone, aligned along the entity's Forward axis.")
    @available{MinUploadedAtFNVersion := 4420}
    sight_detector_component<native><public> := class<final_super>(component, sense_subscription_host):

        @doc("Cone half-angle in radians. Clamped between `0.0` and `pi`.")
        @editable:
            ToolTip := SightHalfAngleToolTip
        var HalfAngle<public><native>:float

        @doc("Cone length in centimeters.")
        @editable:
            ToolTip := SightRangeToolTip
        var Range<public><native>:float

        @doc("Additional radians beyond HalfAngle before an Active detection transitions to Inactive.")
        @editable:
            ToolTip := SightHysteresisAngleToolTip
        var HysteresisAngle<public><native>:float = 0.0

        @doc("Additional centimeters beyond Range before an Active detection transitions to Inactive.")
        @editable:
            ToolTip := SightHysteresisRangeToolTip
        var HysteresisRange<public><native>:float = 0.0

        @doc("Radius in centimeters around the sensor within which emitters are not perceived.")
        @editable:
            ToolTip := SightNearClipRadiusToolTip
        var NearClipRadius<public><native>:float = 0.0

        # Receivers of this detector's events, each with its own filter and delivery record.
        var Subscriptions<private>:[]sight_subscription = array{}

        # Answers the Rewind Debugger's baseline request for this detector.
        @available{MinUploadedAtFNVersion := 4430}
        var TraceHook<private>:?sight_trace_hook = false

        # Succeeds while a Rewind Debugger recording runs.
        IsTraceRecording<private>()<reads><decides>:void = TraceHook?.Recording?

        # Subscription decisions about the event being dispatched, recorded in one call once every subscription has seen it.
        var PendingTraceReceivers<private>:[]entity = array{}
        var PendingTraceSubscriptionIds<private>:[]int = array{}
        var PendingTraceDelivered<private>:[]logic = array{}

        # Queues one subscription's decision for `FlushTraceOffers`.
        QueueTraceOffer<private>(Receiver:entity, SubscriptionId:int, Delivered:logic)<transacts>:void =
            set PendingTraceReceivers += array{Receiver}
            set PendingTraceSubscriptionIds += array{SubscriptionId}
            set PendingTraceDelivered += array{Delivered}

        # Records the queued decisions about Emitter, then clears them.
        FlushTraceOffers<private>(Emitter:component, State:sense_detection_state)<transacts>:void =
            if (PendingTraceReceivers.Length > 0):
                TraceSenseDeliveries(Self, Emitter, State, PendingTraceReceivers, PendingTraceSubscriptionIds, PendingTraceDelivered)
                set PendingTraceReceivers = array{}
                set PendingTraceSubscriptionIds = array{}
                set PendingTraceDelivered = array{}

        # Records the open sightings, then the Actives each subscription holds.
        WriteTraceBaseline<internal>()<transacts>:void =
            for (Emitter -> Data : CurrentSightings):
                TraceSightTransition(Self, Emitter, Emitter.Entity, sense_detection_state.Active, Data.Clarity, Data.Position, Data.DetectorPosition)
            for (Sub : Subscriptions, Emitter -> Event : Sub.Delivered):
                TraceSenseDelivery(Self, Emitter, Sub.Receiver, Sub.Id, sense_detection_state.Active, true)

        # Counter used to give each subscription a unique sense_subscription.Id.
        var NextSubscriptionId<private>:int = 0
        # The latest sight_data for each emitter currently in sight, as of its most recent query.
        # Keyed by emitter rather than by the entity it represents.
        var CurrentSightings<private>:[sight_emitter_component]sight_data = map{}
        # Handle that unregisters this detector from the sight sense. Only set while it has at least one subscriber.
        var Registration<private>:?cancelable = false
        # True once registered, so repeated calls to EnsureRegistered (one per Subscribe) do nothing.
        var Registered<private>:logic = false
        # True between OnBeginSimulation and OnEndSimulation. Subscribe only registers the detector while this is true.
        var Simulating<private>:logic = false
        # Events waiting for delivery. They are added as detections change, and OnSimulate delivers them.
        Queue<private>:sense_dispatch_queue = sense_dispatch_queue{}
        # The handle that every event from this detector uses, created on first use.
        var CachedHandle<private>:?sight_detector_handle = false

        # If subscriptions survived the entity leaving the scene, register this detector again on re-entry.
        OnBeginSimulation<override>():void =
            (super:)OnBeginSimulation()
            set Simulating = true
            set TraceHook = option{sight_trace_hook{Owner := Self, Detector := Self}}
            if (Subscriptions.Length > 0):
                EnsureRegistered()

        # Waits for queued events and delivers them.
        OnSimulate<override>()<suspends>:void =
            loop:
                Queue.WaitForWork()
                Queue.Drain()

        # Ends every detection delivered to a subscriber. The component instance is reused if its entity re-enters the scene,
        # so clear the registration, pending events and delivery records here.
        OnEndSimulation<override>():void =
            set Simulating = false
            if (Reg := Registration?):
                Reg.Cancel()
            set Registration = false
            set Registered = false
            # Cleared before draining, so a subscriber added by a receiver during the drain has no sighting to replay.
            set CurrentSightings = map{}
            # Delivers what is queued first, so every Active a subscriber holds has reached it before it is ended.
            Queue.Drain()
            for (End : TakeDeliveredEnds()):
                if (IsSubscribed[End(0).Id]):
                    End(1).Apply()
                    End(0).Receiver.SendDown(End(1).Event)
            Queue.Clear()
            if (IsTraceRecording[]):
                TraceDetectionsReset(Self)
            (super:)OnEndSimulation()

        # Empties every subscription's delivery record, returning the subscription and the end of each Active it held.
        @available{MinUploadedAtFNVersion := 4420}
        TakeDeliveredEnds<private>()<transacts>:[]tuple(sight_subscription, sight_detection_end) =
            DetectorPosition := Entity.GetGlobalTransform().Translation
            var Ends:[]tuple(sight_subscription, sight_detection_end) = array{}
            for (Sub : Subscriptions):
                for (Emitter -> Held : Sub.Delivered):
                    set Ends += array{(Sub, sight_detection_end{Event := Held, Data := Emitter.GetSightData(DetectorPosition)})}
                    if (IsTraceRecording[]):
                        TraceSenseDelivery(Self, Emitter, Sub.Receiver, Sub.Id, sense_detection_state.Inactive, true)
                set Sub.Delivered = map{}
            Ends

        # Succeeds while the subscription with this id has not been cancelled.
        IsSubscribed<private>(Id:int)<reads><decides>:void =
            Live := for (S : Subscriptions, S.Id = Id) { S }
            Live.Length > 0

        @doc("Subscribes Receiver to sight events.\n{
            }When a `sight_detection_event` from this detector passes Filter, it is sent down to Receiver.\n{
            }Cancel the returned cancelable to unsubscribe.")
        Subscribe<public>(Receiver:entity, Filter:sight_filter)<transacts>:cancelable =
            Sub := sight_subscription{Id := NextSubscriptionId, Receiver := Receiver, Filter := Filter}
            set NextSubscriptionId = NextSubscriptionId + 1
            set Subscriptions = Subscriptions + array{Sub}
            # The first subscriber registers this detector with the sight sense, but only while it is in the scene.
            if (Simulating?):
                EnsureRegistered()
            # Replay the current sightings so a subscriber that joins mid-sighting still receives the Active.
            # This does nothing for the first subscriber, as nothing is in sight yet.
            for (SightedEmitter -> Data : CurrentSightings):
                EnqueueEventTo(Sub, SightedEmitter, sense_detection_state.Active, Data, false)
                if (IsTraceRecording[]):
                    FlushTraceOffers(SightedEmitter, sense_detection_state.Active)
            sense_cancelable{Host := Self, Id := Sub.Id}

        # Registers with the sight sense if not already registered, so it is safe to call repeatedly.
        EnsureRegistered<private>()<transacts>:void =
            if (not Registered?):
                # Only mark as registered if registration succeeded. Otherwise a failed attempt would be treated as
                # done and the detector would never see anything, because nothing retries.
                if (Reg := RegisterDetector()?):
                    set Registration = option{Reg}
                    set Registered = true

        # Unregisters from the sight sense once the last subscription is gone.
        # The cached sightings are discarded too, because a sighting kept after this could never be closed.
        ReleaseRegistrationIfUnused<private>()<transacts>:void =
            if (Subscriptions.Length = 0, Reg := Registration?):
                Reg.Cancel()
                set Registration = false
                set Registered = false
                set CurrentSightings = map{}
                if (IsTraceRecording[]):
                    TraceDetectionsReset(Self)

        # Reached publicly through sight_detector_handle.GetCurrentSightData.
        GetCurrentSightData<internal>(Emitter:sight_emitter_component)<decides><transacts>:sight_data =
            CurrentSightings[Emitter]

        # Called from native code. Returns whether any subscriber's filter currently accepts Emitter.
        AnySubscriberAccepts<internal><native_callable>(Emitter:sight_emitter_component, DetectorPosition:vector3)<transacts>:logic =
            var Accepts:logic = false
            if (SightEmitter := sight_emitter_component[Emitter]):
                # Called on every query, so each subscriber's filter is re-evaluated every time.
                # A filter can change its answer without any sight transition.
                set Accepts = RefreshSubscribers(SightEmitter, SightEmitter.GetSightData(DetectorPosition))
            Accepts

        # Updates each subscriber so that what it has been told matches what its own filter now says.
        # Returns whether any filter accepts, evaluating each filter only once.
        RefreshSubscribers<private>(SightEmitter:sight_emitter_component, Data:sight_data)<transacts>:logic =
            var Sighted:logic = false
            if (CurrentSightings[SightEmitter]):
                set Sighted = true
            # OnSightChange only fires when a detection starts or ends, so refresh the cached data here.
            if (Sighted?):
                if (set CurrentSightings[SightEmitter] = Data) {}
            var AnyAccepts:logic = false
            # Filters share this instance because they cannot keep it. Each subscriber that is sent the event gets its own.
            FilterEvent := BuildEvent(SightEmitter, sense_detection_state.Active, Data)
            for (Sub : Subscriptions):
                var Holding:logic = false
                if (Sub.Delivered[SightEmitter]):
                    set Holding = true
                var FilterAccepts:logic = false
                if (Sub.Filter[FilterEvent]):
                    set FilterAccepts = true
                    set AnyAccepts = true
                var Wanted:logic = false
                if (Sighted?, FilterAccepts?):
                    set Wanted = true
                if (Wanted?, not Holding?):
                    # A separate instance, because it is resent later as the Inactive that ends this subscriber's detection.
                    ActiveEvent := BuildEvent(SightEmitter, sense_detection_state.Active, Data)
                    if (set Sub.Delivered[SightEmitter] = ActiveEvent) {}
                    Queue.Enqueue(Sub.Receiver, ActiveEvent)
                    if (IsTraceRecording[]):
                        TraceSenseDelivery(Self, SightEmitter, Sub.Receiver, Sub.Id, sense_detection_state.Active, true)
                if (Holding?, not Wanted?):
                    EndDelivered(Sub, SightEmitter, Data)
            AnyAccepts

        # Called from native code when the sight sense gains or loses sight of Emitter.
        OnSightChange<internal><native_callable>(Emitter:sight_emitter_component, State:sense_detection_state, DetectorPosition:vector3)<transacts>:void =
            if (SightEmitter := sight_emitter_component[Emitter]):
                Data := SightEmitter.GetSightData(DetectorPosition)
                case (State):
                    sense_detection_state.Active =>
                        if (set CurrentSightings[SightEmitter] = Data) {}
                    sense_detection_state.Inactive =>
                        var Remaining:[sight_emitter_component]sight_data = map{}
                        for (K -> V : CurrentSightings):
                            if (not (K = SightEmitter)):
                                set Remaining = ConcatenateMaps(Remaining, map{K => V})
                        set CurrentSightings = Remaining
                    _ => {}
                EnqueueEvent(SightEmitter, State, Data)

        # --- Event construction --------------------------------------------------------------
        # Creates the event that is delivered to a subscriber.
        # Both delivery and the filter check use this, so they always see the same event.
        BuildEvent<private>(SightEmitter:sight_emitter_component, State:sense_detection_state, Data:sight_data)<transacts>:sight_detection_event =
            sight_detection_event:
                Emitter        := GetEmitterHandle(SightEmitter)
                Detector       := GetHandle()
                DetectedEntity := SightEmitter.GetRepresentedEntity()
                DetectionState := State
                SightData      := Data

        # Returns the handle that events about SightEmitter use, creating it on first use.
        GetEmitterHandle<private>(SightEmitter:sight_emitter_component)<transacts>:component_handle(sight_emitter_component) =
            if (Cached := SightEmitter.HandleCache.Handle?):
                Cached
            else:
                Made := component_handle(sight_emitter_component){Entity := option{SightEmitter.Entity}, Component := option{SightEmitter}}
                set SightEmitter.HandleCache.Handle = option{Made}
                Made

        # Returns the handle that events from this detector use.
        GetHandle<private>()<transacts>:sight_detector_handle =
            if (Cached := CachedHandle?):
                Cached
            else:
                Made := sight_detector_handle{Entity := option{Entity}, Component := option{Self}}
                set CachedHandle = option{Made}
                Made

        # Offers a state change to every subscription. An event that one subscription did not keep is passed to the next, so it is not built again.
        EnqueueEvent<private>(SightEmitter:sight_emitter_component, State:sense_detection_state, Data:sight_data)<transacts>:void =
            var Spare:?sight_detection_event = false
            for (Sub : Subscriptions):
                set Spare = EnqueueEventTo(Sub, SightEmitter, State, Data, Spare)
            if (IsTraceRecording[]):
                FlushTraceOffers(SightEmitter, State)

        # Offers one event to one subscription.
        # Inactive skips the filter, because the filter's result is often the reason sight was lost.
        # Spare is an event for the same change that an earlier subscription did not keep. Returns the event this subscription did not keep, if any.
        EnqueueEventTo<private>(Sub:sight_subscription, SightEmitter:sight_emitter_component, State:sense_detection_state, Data:sight_data, Spare:?sight_detection_event)<transacts>:?sight_detection_event =
            case (State):
                sense_detection_state.Active =>
                    if (Sub.Delivered[SightEmitter]):
                        Spare
                    else:
                        Event := if (Built := Spare?) then Built else BuildEvent(SightEmitter, State, Data)
                        # A filter only reads the event, so a rejected event can be reused. A kept event is sent again later as the Inactive, so only this subscription can have it.
                        if (Sub.Filter[Event]):
                            if (set Sub.Delivered[SightEmitter] = Event) {}
                            Queue.Enqueue(Sub.Receiver, Event)
                            if (IsTraceRecording[]):
                                QueueTraceOffer(Sub.Receiver, Sub.Id, true)
                            false
                        else:
                            if (IsTraceRecording[]):
                                QueueTraceOffer(Sub.Receiver, Sub.Id, false)
                            option{Event}
                sense_detection_state.Inactive =>
                    EndDelivered(Sub, SightEmitter, Data)
                    Spare
                _ =>
                    Event := if (Built := Spare?) then Built else BuildEvent(SightEmitter, State, Data)
                    if (Sub.Filter[Event]):
                        Queue.Enqueue(Sub.Receiver, Event)
                        if (IsTraceRecording[]):
                            QueueTraceOffer(Sub.Receiver, Sub.Id, true)
                    else:
                        if (IsTraceRecording[]):
                            QueueTraceOffer(Sub.Receiver, Sub.Id, false)
                    # Instant events are never stored or changed after delivery, so all subscriptions can share one.
                    option{Event}

        # Resends the Active that `Sub` was sent for `SightEmitter` as the Inactive that ends it, carrying `Data`. Does nothing if none was sent.
        EndDelivered<private>(Sub:sight_subscription, SightEmitter:sight_emitter_component, Data:sight_data)<transacts>:void =
            if (Held := Sub.Delivered[SightEmitter]):
                var Remaining:[sight_emitter_component]sight_detection_event = map{}
                for (K -> V : Sub.Delivered):
                    if (not (K = SightEmitter)):
                        set Remaining = ConcatenateMaps(Remaining, map{K => V})
                set Sub.Delivered = Remaining
                Queue.EnqueueUpdated(Sub.Receiver, Held, sight_detection_end{Event := Held, Data := Data})
                if (IsTraceRecording[]):
                    TraceSenseDelivery(Self, SightEmitter, Sub.Receiver, Sub.Id, sense_detection_state.Inactive, true)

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
            # Discard queued events only when no remaining subscription targets this receiver.
            # Several subscriptions can share a receiver, and the queue is keyed by receiver.
            if (R := CancelledReceiver?):
                if (IsTraceRecording[]):
                    TraceSubscriptionReset(Self, R, Id)
                var StillSubscribed:logic = false
                for (S : Remaining):
                    if (S.Receiver = R):
                        set StillSubscribed = true
                if (not StillSubscribed?):
                    Queue.RemoveFor(R)
            # When the last subscriber is removed, the detector unregisters from the sight sense.
            ReleaseRegistrationIfUnused()

        # Registers this detector with the sight sense. Cancel the returned handle to unregister it.
        # Returns false if the sense refused the registration.
        RegisterDetector<internal>()<transacts>:?cancelable =
            if (RegisterSightDetector(Self)?):
                option{sight_detector_registration{Detector := Self}}
            else:
                false

    @doc("Handle to a `sight_detector_component`. Use to read the current sight_data for an emitter during an active detection.")
    @available{MinUploadedAtFNVersion := 4420}
    sight_detector_handle<public> := class<computes><final><epic_internal>(component_handle(sight_detector_component)):
        @doc("Returns the current sight_data for the given emitter as seen by this detector.\n{
            }Fails if the detector is not currently detecting the given emitter.")
        GetCurrentSightData<public>(Emitter:component_handle(sight_emitter_component))<decides><transacts>:sight_data =
            GetComponent[].GetCurrentSightData[Emitter.GetComponent[]]

    # Holds the handle that events about one sight emitter use, once an event first needs it.
    # A separate class declared after sight_emitter_component, because the emitter cannot have a field of this type itself (Verse error V3509).
    @available{MinUploadedAtFNVersion := 4420}
    sight_emitter_component_handle_cache<internal> := class:
        var Handle<internal>:?component_handle(sight_emitter_component) = false

    @doc("Perception event for Sight.")
    @available{MinUploadedAtFNVersion := 4420}
    sight_detection_event<public> := class(sense_detection_event):
        @doc("The `sight_emitter_component` that produced this detection.")
        Emitter<public>:component_handle(sight_emitter_component)
        @doc("The `sight_detector_component` that observed this detection.")
        Detector<public>:sight_detector_handle
        @doc("The entity this perception attributes to.")
        DetectedEntity<override>:entity_handle
        @doc("The `sight_data` from when the detection began. When the detection ends, it is updated to what the emitter reports at that moment.")
        var<internal> SightData<public>:sight_data

    # Handle returned from `sight_emitter_component.RegisterEmitter`. Cancelling unregisters the emitter.
    @available{MinUploadedAtFNVersion := 4420}
    sight_emitter_registration<internal> := class(cancelable):
        # The emitter this handle unregisters.
        Emitter<internal>:sight_emitter_component
        # Set to false by the first Cancel, so unregistration only happens once. Unrelated to detection state.
        var Active<private>:logic = true

        # Unregisters the emitter.
        Cancel<override>()<transacts>:void =
            if (Active?):
                set Active = false
                UnregisterSightEmitter(Emitter)

    # Handle returned from `sight_detector_component.RegisterDetector`. Cancelling unregisters the detector.
    @available{MinUploadedAtFNVersion := 4420}
    sight_detector_registration<internal> := class(cancelable):
        # The detector this handle unregisters.
        Detector<internal>:sight_detector_component
        # Set to false by the first Cancel, so unregistration only happens once. Unrelated to detection state.
        var Active<private>:logic = true

        # Unregisters the detector.
        Cancel<override>()<transacts>:void =
            if (Active?):
                set Active = false
                UnregisterSightDetector(Detector)

    # Writes a sight detector's baseline for the Rewind Debugger.
    @available{MinUploadedAtFNVersion := 4430}
    sight_trace_hook<internal> := class(perception_trace_hook):
        # The detector whose state this writes.
        Detector<internal>:sight_detector_component

        WriteTraceBaseline<override>()<transacts>:void = Detector.WriteTraceBaseline()
