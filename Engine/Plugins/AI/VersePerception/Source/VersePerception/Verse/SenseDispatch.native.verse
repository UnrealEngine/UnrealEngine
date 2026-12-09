# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@available{MinUploadedAtFNVersion := 4310}
Perception<public> := module:
    @doc("A change to an event that has already been delivered. It is applied just before the delivery it is queued with, so earlier deliveries of the event that are still queued see it unchanged.")
    @available{MinUploadedAtFNVersion := 4420}
    sense_event_update<internal> := class<abstract>:
        @doc("Applies the change to the event.")
        Apply<internal>()<transacts>:void

    @doc("Per-detector queue of (Receiver, Event, Update) deliveries. Enqueue from a detection callback (in-transaction); Drain from OnSimulate (out-of-transaction).")
    @available{MinUploadedAtFNVersion := 4300}
    sense_dispatch_queue<internal> := class:
        # Queued (Receiver, Event, Update) deliveries. When set, Update changes Event just before it is sent.
        # Depends on `/Verse.org/Perception/sense_event_update`, which is gated at `44.20`.
        @available{MinUploadedAtFNVersion := 4420}
        var Pending<private>:[]tuple(entity, scene_event, ?sense_event_update) = array{}

        # A plain event suffices: the loop only awaits, and the raise happens in C++.
        WakeEvent<private>:event() = event(){}
        
        # Latches a wake raised while the loop was awake, so none is lost between WaitForWork and the
        # next Await.
        var Woken<private>:logic = false

        @doc("Queue an event for delivery to Receiver on the next drain, and wake the owning detector's OnSimulate loop. Transactional: safe to call from a detection callback inside its enclosing transaction (a var write rolls back with the transaction if it aborts).")
        Enqueue<internal>(Receiver:entity, Event:scene_event)<transacts>:void =
            NoUpdate:?sense_event_update = false
            set Pending = Pending + array{(Receiver, Event, NoUpdate)}
            Wake()

        @doc("Queues an event that has already been delivered for delivery again. Update is applied just before it is sent, so earlier deliveries of the event that are still queued see it unchanged.")
        # Depends on `/Verse.org/Perception/sense_event_update`, which is gated at `44.20`.
        @available{MinUploadedAtFNVersion := 4420}
        EnqueueUpdated<internal>(Receiver:entity, Event:scene_event, Update:sense_event_update)<transacts>:void =
            set Pending = Pending + array{(Receiver, Event, option{Update})}
            Wake()

        # The number of queued deliveries. A detector compares it before and after an offer to learn whether the offer was delivered.
        PendingCount<internal>()<reads>:int = Pending.Length

        @doc("Raise the owning detector's OnSimulate loop. Enqueue calls this; owners also call it directly for non-delivery work that must run outside a transaction (touch's listener reconcile).")
        Wake<internal>()<transacts>:void =
            set Woken = true
            SignalWake(WakeEvent)

        @doc("Park until woken, then yield one tick. The Sleep is load-bearing: Signal resumes awaiting tasks synchronously inside the signaller's transaction, and everything the caller does next (SendDown, collide-event Subscribe/Cancel) is no_rollback. Woken is cleared BEFORE the Sleep so a wake arriving during the yield is not swallowed.")
        WaitForWork<internal>()<suspends>:void =
            if (not Woken?):
                WakeEvent.Await()
            set Woken = false
            Sleep(0.0)

        @doc("Drop every undelivered event without sending it. For end-of-simulation, once the detector has drained the queue and ended its detections.")
        Clear<internal>():void =
            set Pending = array{}

        @doc("Drop every queued delivery for one receiver, leaving other receivers' deliveries in place. For a receiver whose last subscription has been cancelled, so it is not handed events queued before the cancel.")
        RemoveFor<internal>(Receiver:entity)<transacts>:void =
            var Kept:[]tuple(entity, scene_event, ?sense_event_update) = array{}
            for (Delivery : Pending):
                if (not (Delivery(0) = Receiver)):
                    set Kept = Kept + array{Delivery}
            set Pending = Kept

        @doc("Deliver every queued event via Receiver.SendDown, then clear the queue. Call from OnSimulate (a <suspends> context, outside any transaction) because SendDown is not <transacts>.")
        Drain<internal>():void =
            for (Delivery : Pending):
                if (Update := Delivery(2)?):
                    Update.Apply()
                Delivery(0).SendDown(Delivery(1))
            set Pending = array{}
