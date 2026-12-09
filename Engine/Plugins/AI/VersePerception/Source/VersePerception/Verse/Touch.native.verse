# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/SpatialMath }
using { /Verse.org/Simulation }

@available{MinUploadedAtFNVersion := 4310}
Perception<public> := module:
    @doc("Touch perception data. Carries the underlying collision_hit verbatim so consumers get impulse, contact location, normal, other-entity reference, and any other collision fields the platform exposes.")
    @experimental
    @available{MinUploadedAtFNVersion := 4300}
    touch_data<public> := class<castable>:
        @doc("The collision hit that produced this detection.")
        Hit<public>:collision_hit

    @doc("Predicate invoked per touch_detection_event; deciding delivers the event to the subscriber.")
    @experimental
    @available{MinUploadedAtFNVersion := 4420}
    touch_filter<public> := type{_(:touch_detection_event)<decides><reads>:void}

    # One receiver's subscription to touch events, plus the Active it was sent for each emitter it is still touching.
    @experimental
    @available{MinUploadedAtFNVersion := 4420}
    touch_subscription<internal> := class(sense_subscription(touch_filter)):
        # The Active event sent for each emitter. It is resent as the Inactive that ends the detection.
        var Delivered<internal>:[touch_emitter_component]touch_detection_event = map{}

    # Ends a delivered `touch_detection_event` when its Inactive is sent. A delivery of its Active that is still queued sees it as Active.
    @experimental
    @available{MinUploadedAtFNVersion := 4420}
    touch_detection_end<internal> := class(sense_event_update):
        # The event to end.
        Event<internal>:touch_detection_event
        # The `touch_data` when the contact ended.
        Data<internal>:touch_data

        Apply<override>()<transacts>:void =
            Event.SetDetectionState(sense_detection_state.Inactive)
            set Event.TouchData = Data

    @doc("Marks an entity as something that can be touched. Placement matters: collisions look upward through the scene graph from the colliding entity to find the nearest ancestor bearing a touch_emitter_component; a collision with no touch_emitter anywhere in the ancestry fires no event.")
    @experimental
    @available{MinUploadedAtFNVersion := 4300}
    touch_emitter_component<public> := class<final_super>(component):
        @doc("The entity this emitter attributes perceptions to. Defaults to the emitter's own entity; override for dynamic attribution.")
        GetRepresentedEntity<public>()<transacts>:entity_handle = MakeEntityHandle(Entity)

        # Detectors currently holding an open contact with this emitter.
        @available{MinUploadedAtFNVersion := 4420}
        var Observers<private>:[]touch_detector_component = array{}

        # Idempotent: the seam can re-fire begin-collide for a pair with no intervening end.
        @available{MinUploadedAtFNVersion := 4420}
        AddObserver<internal>(Detector:touch_detector_component)<transacts>:void =
            var Known:logic = false
            for (D : Observers):
                if (D = Detector):
                    set Known = true
            if (not Known?):
                set Observers = Observers + array{Detector}

        # Drops Detector's registration once it has no open contact with this emitter.
        @available{MinUploadedAtFNVersion := 4420}
        RemoveObserver<internal>(Detector:touch_detector_component)<transacts>:void =
            var Remaining:[]touch_detector_component = array{}
            for (D : Observers):
                if (not (D = Detector)):
                    set Remaining = Remaining + array{D}
            set Observers = Remaining

        # Announce departure so each observer closes its residency. Runs for RemoveFromEntity and for the
        # parent entity leaving the scene; neither delivers an end-collide this emitter can still be resolved from.
        OnRemovingFromScene<override>():void =
            for (D : Observers):
                D.CloseContactWith(Self)
            set Observers = array{}
            (super:)OnRemovingFromScene()

    @doc("One live part-to-part contact. Keyed on both sides because the seam tracks contacts per source part, so two of this detector's parts against a single emitter part are two distinct contacts.")
    @experimental
    @available{MinUploadedAtFNVersion := 4300}
    touch_part_contact<internal> := class:
        # This detector's own mesh_part in the contact.
        DetectorPart<internal>:mesh_part
        # The emitter's mesh_part in the contact.
        EmitterPart<internal>:mesh_part

    @doc("Cached live contact with one emitter: the emitter, the latest touch_data, and the part pairs currently touching, so Inactive fires only when the last pair ends. Pairs are held by identity rather than counted: the seam does not guarantee one end-collide per begin-collide, and a count drifts upward and strands residency Active. The emitter is retained rather than re-resolved, so a contact can still be closed after its component is gone.")
    @experimental
    @available{MinUploadedAtFNVersion := 4300}
    touch_contact<internal> := class:
        # Retained rather than re-resolved, so the contact can close after the component is gone.
        Emitter<internal>:touch_emitter_component
        # Latest hit for this contact, refreshed on every continuing-collide.
        Data<internal>:touch_data
        # Part pairs currently touching; emptying this closes the contact.
        Parts<internal>:[]touch_part_contact

    TouchMeshesToolTip<localizes>:message = "Mesh components whose collision events feed this detector. Left empty, the detector uses a mesh_component on its own entity at simulation start."

    @doc("Marks an entity as something that perceives touch. Sources collision events from its Meshes. The detector defers subscribing to those mesh events until it has at least one subscriber, and tears the subscriptions down when the last subscriber cancels.")
    @experimental
    @available{MinUploadedAtFNVersion := 4420}
    touch_detector_component<public> := class<final_super>(component, sense_subscription_host):
        @doc("Mesh components whose collision events feed this detector. Multiple meshes suit entities like vehicles with many collision-participating meshes but one touch listener. Left empty, the detector uses a mesh_component on its own entity at simulation start.")
        @editable:
            ToolTip := TouchMeshesToolTip
        var<private> Meshes<public>:[]mesh_component = array{}

        # Receivers listening to this detector. Not to be confused with MeshSubscriptions below, which are
        # this detector's own listeners on its meshes' collide events.
        # Depends on `/Verse.org/Perception/touch_subscription`, which is gated at `44.00`.
        @available{MinUploadedAtFNVersion := 4400}
        var Subscriptions<private>:[]touch_subscription = array{}

        # Answers the Rewind Debugger's baseline request for this detector.
        @available{MinUploadedAtFNVersion := 4430}
        var TraceHook<private>:?touch_trace_hook = false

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

        # Records the current contacts, then the Actives each subscription holds.
        WriteTraceBaseline<internal>()<transacts>:void =
            for (Contact : CurrentTouches):
                TraceTouchTransition(Self, Contact.Emitter, Contact.Emitter.Entity, sense_detection_state.Active)
            for (Sub : Subscriptions, Emitter -> Event : Sub.Delivered):
                TraceSenseDelivery(Self, Emitter, Sub.Receiver, Sub.Id, sense_detection_state.Active, true)

        # Monotonic source for sense_subscription.Id.
        var NextSubscriptionId<private>:int = 0
        # Live only while this detector has at least one subscriber.
        var MeshSubscriptions<private>:[]cancelable = array{}
        # Whether MeshSubscriptions are currently live.
        var Wired<private>:logic = false
        # Set by Add/RemoveMeshComponents to request a re-wire on the next tick.
        var MeshesDirty<private>:logic = false
        # Keyed by emitter ENTITY, not component: residency is reported per emitter, while the parts
        # touching it are tracked inside touch_contact.
        var CurrentTouches<private>:[entity]touch_contact = map{}
        # Deferred delivery: the collide callbacks enqueue, OnSimulate drains.
        Queue<private>:sense_dispatch_queue = sense_dispatch_queue{}

        # Internal diagnostics
        
        @doc("Live collide listeners: three per collidable mesh_part while subscribed, zero otherwise.")
        var DebugListenerCount<epic_internal>:int = 0
        @doc("Begin-collide callbacks received.")
        var DebugEnterFires<epic_internal>:int = 0
        @doc("End-collide callbacks received.")
        var DebugExitFires<epic_internal>:int = 0
        @doc("Continuing-collide callbacks received; steady while a contact is live.")
        var DebugContinuedFires<epic_internal>:int = 0
        @doc("Hits with no identifiable mesh_part, where residency falls back to closing on the first end-collide.")
        var DebugPartUnresolved<epic_internal>:int = 0
        @doc("Contacts closed by an emitter announcing its removal rather than by an end-collide.")
        var DebugEmitterClosed<epic_internal>:int = 0
        @doc("Begin-collide hits whose other party resolved to a touch_emitter_component up the ancestry.")
        var DebugEmitterResolved<epic_internal>:int = 0
        @doc("Begin-collide hits with no touch_emitter_component anywhere up the ancestry.")
        var DebugEmitterMissed<epic_internal>:int = 0
        @doc("Events handed to the dispatch queue: one per accepting subscriber per event.")
        var DebugEnqueued<epic_internal>:int = 0

        # Default Meshes to the mesh_component on this detector's own entity when none are authored.
        OnBeginSimulation<override>():void =
            (super:)OnBeginSimulation()
            set TraceHook = option{touch_trace_hook{Owner := Self, Detector := Self}}
            if (Meshes.Length = 0, M := Entity.GetComponent[mesh_component]):
                set Meshes = array{M}

        # Reconcile listener wiring, then deliver queued events.
        OnSimulate<override>()<suspends>:void =
            loop:
                Queue.WaitForWork()
                ReconcileMeshSubscriptions()
                Queue.Drain()

        # End every detection delivered to a subscriber, tear down the collide listeners and reset wiring state,
        # so this instance works again if its entity re-enters the scene.
        OnEndSimulation<override>():void =
            # Torn down before draining, so a subscriber added by a receiver during the drain has no contact to replay.
            Contacts := CurrentTouches
            TearDownMeshSubscriptions()
            # The instance is reused if its entity re-enters the scene, so leave no wiring state or
            # queued work behind. Subscriptions deliberately survive: they are what makes the reconcile
            # re-wire on resume, and clearing them would silently void every cancelable a subscriber holds.
            set Wired = false
            set MeshesDirty = false
            # Delivers what is queued first, so every Active a subscriber holds has reached it before it is ended.
            Queue.Drain()
            for (End : TakeDeliveredEnds(Contacts)):
                if (IsSubscribed[End(0).Id]):
                    End(1).Apply()
                    End(0).Receiver.SendDown(End(1).Event)
            Queue.Clear()
            if (IsTraceRecording[]):
                TraceDetectionsReset(Self)
            (super:)OnEndSimulation()

        # Empties every subscription's delivery record, returning the subscription and the end of each Active it held.
        @available{MinUploadedAtFNVersion := 4420}
        TakeDeliveredEnds<private>(Contacts:[entity]touch_contact)<transacts>:[]tuple(touch_subscription, touch_detection_end) =
            var Ends:[]tuple(touch_subscription, touch_detection_end) = array{}
            for (Sub : Subscriptions):
                for (Emitter -> Held : Sub.Delivered):
                    Data := if (Contact := Contacts[Emitter.Entity]) then Contact.Data else Held.TouchData
                    set Ends += array{(Sub, touch_detection_end{Event := Held, Data := Data})}
                    if (IsTraceRecording[]):
                        TraceSenseDelivery(Self, Emitter, Sub.Receiver, Sub.Id, sense_detection_state.Inactive, true)
                set Sub.Delivered = map{}
            Ends

        # Succeeds while the subscription with this id has not been cancelled.
        IsSubscribed<private>(Id:int)<reads><decides>:void =
            Live := for (S : Subscriptions, S.Id = Id) { S }
            Live.Length > 0

        @doc("Subscribe Receiver to touch events from this detector. Filter runs against each event; deciding delivers to Receiver.OnReceive (via SendDown). Cancel the returned cancelable to unsubscribe. On the first subscriber the detector wires up its mesh collision listeners.")
        Subscribe<public>(Receiver:entity, Filter:touch_filter)<transacts>:cancelable =
            Sub := touch_subscription{Id := NextSubscriptionId, Receiver := Receiver, Filter := Filter}
            set NextSubscriptionId = NextSubscriptionId + 1
            set Subscriptions = Subscriptions + array{Sub}
            # Without this, a subscriber joining mid-contact would later get an Inactive for a touch it never saw begin.
            for (Ent -> Contact : CurrentTouches):
                EnqueueEventTo(Sub, Contact.Emitter, sense_detection_state.Active, Contact.Data)
                if (IsTraceRecording[]):
                    FlushTraceOffers(Contact.Emitter, sense_detection_state.Active)
            Queue.Wake()
            sense_cancelable{Host := Self, Id := Sub.Id}

        @doc("Add mesh components to the detector's collision-event sources. If the detector currently has active subscribers, the collision listeners are re-wired immediately to include the new meshes.")
        AddMeshComponents<public>(NewMeshes:[]mesh_component)<transacts>:void =
            set Meshes = Meshes + NewMeshes
            if (Subscriptions.Length > 0):
                set MeshesDirty = true
                Queue.Wake()

        @doc("Remove mesh components from the detector's collision-event sources. If the detector currently has active subscribers, the collision listeners are re-wired to drop the removed meshes.")
        RemoveMeshComponents<public>(TargetMeshes:[]mesh_component)<transacts>:void =
            var Remaining:[]mesh_component = array{}
            for (M : Meshes):
                var Keep:logic = true
                for (T : TargetMeshes):
                    if (M = T):
                        set Keep = false
                if (Keep?):
                    set Remaining = Remaining + array{M}
            set Meshes = Remaining
            if (Subscriptions.Length > 0):
                set MeshesDirty = true
                Queue.Wake()

        # --- Collision wiring ----------------------------------------------------------------
        # Reconcile the mesh collision listeners against subscriber demand: wire on the first subscriber, tear down on
        # the last, re-wire when the mesh set changed. Runs from OnSimulate because only a <suspends> context permits
        # the no_rollback collide-event APIs.
        ReconcileMeshSubscriptions<private>():void =
            if (Subscriptions.Length > 0):
                if (not Wired?):
                    WireMeshSubscriptions()
                    set Wired = true
                    # A mesh set changed before the first wire is already covered by this wire.
                    set MeshesDirty = false
                else if (MeshesDirty?):
                    # Flush BEFORE teardown: the engine re-fires no begin for a contact that never physically separated, so a subscriber would keep a dangling Active.
                    for (Ent -> Contact : CurrentTouches):
                        EnqueueEvent(Contact.Emitter, sense_detection_state.Inactive, Contact.Data)
                    TearDownMeshSubscriptions()
                    if (IsTraceRecording[]):
                        TraceDetectionsReset(Self)
                    WireMeshSubscriptions()
                    set MeshesDirty = false
            else if (Wired?):
                TearDownMeshSubscriptions()
                if (IsTraceRecording[]):
                    TraceDetectionsReset(Self)
                set Wired = false
                # Left set, it would force a needless teardown+rewire on the next wake.
                set MeshesDirty = false

        # Subscribe the three collide callbacks to every collision-bearing mesh_part on this detector's Meshes.
        # Begin/end drive residency; continuing refreshes the cached touch_data. Plain (not <transacts>): the collide-
        # event accessors are no_rollback, so this runs only from the OnSimulate reconcile path.
        WireMeshSubscriptions<private>():void =
            for (Mesh : Meshes):
                for (Part : Mesh.GetMeshParts(), Collision := has_collision[Part]):
                    set MeshSubscriptions += array{ Collision.GetBeginCollisionEvent().Subscribe(OnCollisionEntered) }
                    set MeshSubscriptions += array{ Collision.GetEndCollisionEvent().Subscribe(OnCollisionExited) }
                    set MeshSubscriptions += array{ Collision.GetCollisionEvent().Subscribe(OnCollisionContinued) }
            set DebugListenerCount = MeshSubscriptions.Length  # DEBUG(touch-bringup): 0 => no collidable mesh_part on the wired Meshes; else 3x collidable parts (begin+end+continuing).

        # Cancel every live mesh collision listener and drop all cached contacts. Clearing the contacts is load-
        # bearing: with the listeners gone an open contact can never receive its end-collide, so a retained entry is
        # phantom residency that no later re-subscribe could close. Plain (not <transacts>): cancelling a collide-
        # event listener is no_rollback.
        TearDownMeshSubscriptions<private>():void =
            for (Listener : MeshSubscriptions):
                Listener.Cancel()
            set MeshSubscriptions = array{}
            for (Ent -> Contact : CurrentTouches):
                Contact.Emitter.RemoveObserver(Self)
            set CurrentTouches = map{}
            set DebugListenerCount = 0

        # Maps have no remove, so dropping a contact means rebuilding without its key.
        DropContact<private>(Key:entity)<transacts>:void =
            var Remaining:[entity]touch_contact = map{}
            for (K -> V : CurrentTouches):
                if (not (K = Key)):
                    set Remaining = ConcatenateMaps(Remaining, map{K => V})
            set CurrentTouches = Remaining

        # Close residency for an emitter that is leaving the scene, called by the emitter itself. Without this the
        # subscriber keeps a dangling Active forever and the map key holds the departed entity alive.
        CloseContactWith<internal>(Emitter:touch_emitter_component)<transacts>:void =
            if (Contact := CurrentTouches[Emitter.Entity]):
                DropContact(Emitter.Entity)
                set DebugEmitterClosed += 1  # DEBUG(touch-bringup): residency closed by the emitter's announcement, not an end-collide.
                EnqueueEvent(Emitter, sense_detection_state.Inactive, Contact.Data)

        # Walk up the scene graph from Ent to the nearest ancestor (Ent included) bearing a touch_emitter_component.
        # Fails if no ancestor carries one.
        FindTouchEmitter<private>(Ent:entity)<decides><transacts>:touch_emitter_component =
            if (Found := Ent.GetComponent[touch_emitter_component]):
                Found
            else:
                FindTouchEmitter[Ent.GetParent[]]

        # Begin-collide callback. Runs in a transactional context, so it may only enqueue - never SendDown. Records
        # the touching mesh_part against the emitter resolved up the ancestry. Active is enqueued only for an emitter
        # that had no open contact, collapsing N part contacts into one residency.
        OnCollisionEntered<private>(Hits:generator(collision_hit)):void =
            set DebugEnterFires += 1  # DEBUG(touch-bringup): begin-collide callback fired at all.
            for (Hit : Hits):
                if (TouchEmitter := FindTouchEmitter[OtherEntity[Hit]]):
                    set DebugEmitterResolved += 1  # DEBUG(touch-bringup): other party had a touch_emitter ancestor.
                    Data := touch_data{ Hit := Hit }
                    var WasOpen:logic = false
                    var Parts:[]touch_part_contact = array{}
                    if (Contact := CurrentTouches[TouchEmitter.Entity]):
                        set WasOpen = true
                        set Parts = Contact.Parts
                    # The seam can re-fire begin for a pair with no intervening end; holding it twice would strand residency open once they separate.
                    if (DetectorPart := Hit.SourceMeshHandle.GetMeshPart[], EmitterPart := Hit.TargetMeshHandle.GetMeshPart[]):
                        var Known:logic = false
                        for (P : Parts):
                            if (P.DetectorPart = DetectorPart, P.EmitterPart = EmitterPart):
                                set Known = true
                        if (not Known?):
                            set Parts += array{touch_part_contact{DetectorPart := DetectorPart, EmitterPart := EmitterPart}}
                    else:
                        set DebugPartUnresolved += 1  # DEBUG(touch-bringup): hit carried no identifiable mesh_part.
                    set CurrentTouches = ConcatenateMaps(CurrentTouches,
                        map{TouchEmitter.Entity => touch_contact{Emitter := TouchEmitter, Data := Data, Parts := Parts}})
                    # Keyed on the entry existing, not on Parts being non-empty, so an unidentifiable pair still opens a contact.
                    if (not WasOpen?):
                        TouchEmitter.AddObserver(Self)
                        EnqueueEvent(TouchEmitter, sense_detection_state.Active, Data)
                else:
                    set DebugEmitterMissed += 1  # DEBUG(touch-bringup): collided, but no touch_emitter up the ancestry.

        # End-collide callback. Removes the ending mesh_part from the emitter's touching set; emptying it drops the
        # contact and enqueues one Inactive carrying the last-known touch_data. An end-collide with no cached contact
        # is ignored: no Active was sent for it, so an unpaired Inactive would be wrong.
        OnCollisionExited<private>(Hits:generator(collision_hit)):void =
            set DebugExitFires += 1  # DEBUG(touch-bringup): end-collide callback fired at all.
            for (Hit : Hits):
                if (TouchEmitter := FindTouchEmitter[OtherEntity[Hit]], Contact := CurrentTouches[TouchEmitter.Entity]):
                    # An unidentifiable pair empties the set and closes the contact: ending early is better than reporting a touch that has ended, and the next begin reopens it.
                    var Parts:[]touch_part_contact = array{}
                    if (DetectorPart := Hit.SourceMeshHandle.GetMeshPart[], EmitterPart := Hit.TargetMeshHandle.GetMeshPart[]):
                        for (P : Contact.Parts):
                            var Ending:logic = false
                            if (P.DetectorPart = DetectorPart, P.EmitterPart = EmitterPart):
                                set Ending = true
                            if (not Ending?):
                                set Parts += array{P}
                    else:
                        set DebugPartUnresolved += 1
                    if (Parts.Length > 0):
                        set CurrentTouches = ConcatenateMaps(CurrentTouches,
                            map{TouchEmitter.Entity => touch_contact{Emitter := Contact.Emitter, Data := Contact.Data, Parts := Parts}})
                    else:
                        DropContact(TouchEmitter.Entity)
                        TouchEmitter.RemoveObserver(Self)
                        EnqueueEvent(TouchEmitter, sense_detection_state.Inactive, Contact.Data)

        # Continuing-contact callback: refreshes the cached touch_data so GetCurrentTouchData reports live values
        # rather than the enter-frame snapshot. Emits no events, and refreshes an existing entry only.
        OnCollisionContinued<private>(Hits:generator(collision_hit)):void =
            set DebugContinuedFires += 1  # DEBUG(touch-bringup): continuing-collide callback fired at all.
            for (Hit : Hits):
                if (TouchEmitter := FindTouchEmitter[OtherEntity[Hit]], Contact := CurrentTouches[TouchEmitter.Entity]):
                    Data := touch_data{ Hit := Hit }
                    set CurrentTouches = ConcatenateMaps(CurrentTouches,
                        map{TouchEmitter.Entity => touch_contact{Emitter := Contact.Emitter, Data := Data, Parts := Contact.Parts}})

        # --- Event construction --------------------------------------------------------------
        # Offer a transition to each subscriber.
        EnqueueEvent<private>(TouchEmitter:touch_emitter_component, State:sense_detection_state, Data:touch_data)<transacts>:void =
            if (IsTraceRecording[]):
                TraceTouchTransition(Self, TouchEmitter, TouchEmitter.Entity, State)
            for (Sub : Subscriptions):
                EnqueueEventTo(Sub, TouchEmitter, State, Data)
            if (IsTraceRecording[]):
                FlushTraceOffers(TouchEmitter, State)

        # Active is delivered if the filter accepts it and the subscriber is not already holding one for TouchEmitter.
        # Inactive resends the held Active with its state and data updated. It skips the filter, so every delivered Active is ended.
        # Depends on `/Verse.org/Perception/touch_subscription`, which is gated at `44.00`.
        @available{MinUploadedAtFNVersion := 4400}
        EnqueueEventTo<private>(Sub:touch_subscription, TouchEmitter:touch_emitter_component, State:sense_detection_state, Data:touch_data)<transacts>:void =
            case (State):
                sense_detection_state.Active =>
                    Event := touch_detection_event:
                        Emitter        := component_handle(touch_emitter_component){Entity := option{TouchEmitter.Entity}, Component := option{TouchEmitter}}
                        Detector       := touch_detector_handle{Entity := option{Entity}, Component := option{Self}}
                        DetectedEntity := TouchEmitter.GetRepresentedEntity()
                        DetectionState := State
                        TouchData      := Data
                    if (not Sub.Delivered[TouchEmitter]):
                        if (Sub.Filter[Event]):
                            set Sub.Delivered = ConcatenateMaps(Sub.Delivered, map{TouchEmitter => Event})
                            set DebugEnqueued += 1  # DEBUG(touch-bringup): an accepting subscriber got an event enqueued.
                            Queue.Enqueue(Sub.Receiver, Event)
                            if (IsTraceRecording[]):
                                QueueTraceOffer(Sub.Receiver, Sub.Id, true)
                        else:
                            if (IsTraceRecording[]):
                                QueueTraceOffer(Sub.Receiver, Sub.Id, false)
                sense_detection_state.Inactive =>
                    if (Held := Sub.Delivered[TouchEmitter]):
                        var Remaining:[touch_emitter_component]touch_detection_event = map{}
                        for (K -> V : Sub.Delivered):
                            if (not (K = TouchEmitter)):
                                set Remaining = ConcatenateMaps(Remaining, map{K => V})
                        set Sub.Delivered = Remaining
                        set DebugEnqueued += 1
                        Queue.EnqueueUpdated(Sub.Receiver, Held, touch_detection_end{Event := Held, Data := Data})
                        if (IsTraceRecording[]):
                            QueueTraceOffer(Sub.Receiver, Sub.Id, true)
                # Touch never emits Instant.
                _ => {}

        # Reached publicly through touch_detector_handle.GetCurrentTouchData.
        GetCurrentTouchData<internal>(Emitter:touch_emitter_component)<decides><transacts>:touch_data =
            CurrentTouches[Emitter.Entity].Data

        @doc("Remove a subscription by id; on the last subscriber, tear down the mesh collision listeners.")
        RemoveSubscriptionById<override>(Id:int)<transacts>:void =
            var Remaining:[]touch_subscription = array{}
            var CancelledReceiver:?entity = false
            for (S : Subscriptions):
                if (S.Id = Id):
                    set CancelledReceiver = option{S.Receiver}
                else:
                    set Remaining = Remaining + array{S}
            set Subscriptions = Remaining
            # Anything already queued for this receiver would otherwise still be delivered after the cancel.
            # Only drop it once no subscription targets that receiver - several may share one, and the queue
            # is keyed by receiver rather than by subscription.
            if (R := CancelledReceiver?):
                if (IsTraceRecording[]):
                    TraceSubscriptionReset(Self, R, Id)
                var StillSubscribed:logic = false
                for (S : Remaining):
                    if (S.Receiver = R):
                        set StillSubscribed = true
                if (not StillSubscribed?):
                    Queue.RemoveFor(R)
            Queue.Wake()

        # The other party is the Target side: the seam always reports the part we subscribed on as Source,
        # so this needs no self-vs-other test. <decides> because a hit end need not name an accessible entity.
        OtherEntity<private>(Hit:collision_hit)<reads><decides>:entity =
            Hit.TargetMeshHandle.GetEntity[]

    @doc("Handle to a `touch_detector_component`.")
    @experimental
    @available{MinUploadedAtFNVersion := 4420}
    touch_detector_handle<public> := class<computes><final><epic_internal>(component_handle(touch_detector_component)):
        @doc("Return the latest touch_data cached for Emitter. Succeeds while the detector has an open contact with it, fails otherwise. Refreshed on every continuing-collide signal.")
        GetCurrentTouchData<public>(Emitter:component_handle(touch_emitter_component))<decides><transacts>:touch_data =
            GetComponent[].GetCurrentTouchData[Emitter.GetComponent[]]

    @doc("Perception event for touch. `DetectionState` is `Active` on the first `mesh_part` contact with an emitter, and the same instance is sent again as `Inactive` when the last part separates. Touch never sends `Instant`.\n{
    }`TouchData` is taken when the contact begins and when it ends. To follow the contact while it lasts, call `Detector.GetCurrentTouchData` during `Active`. Cast an incoming `scene_event` with `touch_detection_event[E]` for typed access.")
    @experimental
    @available{MinUploadedAtFNVersion := 4420}
    touch_detection_event<public> := class(sense_detection_event):
        @doc("The emitter that was touched.")
        Emitter<public>:component_handle(touch_emitter_component)
        @doc("The detector that felt the touch.")
        Detector<public>:touch_detector_handle
        @doc("The contact from when it began. When the contact ends, it is updated to the last contact reported.")
        var<internal> TouchData<public>:touch_data

    # Writes a touch detector's baseline for the Rewind Debugger.
    @experimental
    @available{MinUploadedAtFNVersion := 4430}
    touch_trace_hook<internal> := class(perception_trace_hook):
        # The detector whose state this writes.
        Detector<internal>:touch_detector_component

        WriteTraceBaseline<override>()<transacts>:void = Detector.WriteTraceBaseline()
