# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Perception }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@doc("Awareness remembers what Perception senses detect, and retention modifiers decide how long it is kept.")
@available{MinUploadedAtFNVersion := 4420}
Perception<public> := module:
    @doc("The decision on whether to keep a detection after it is lost, passed through each retention modifier in turn.")
    @available{MinUploadedAtFNVersion := 4420}
    retention_decision<public> := struct<computes>:
        @doc("The event that last updated the detection.")
        Event<public>:sense_detection_event

        @doc("Seconds since the detection was lost.")
        SecondsSinceDetection<public>:float

        @doc("Whether the detection is kept. Each modifier that applies sets it.")
        ShouldRetain<public>:logic

        @doc("Whether any detection of the same entity is still detected.")
        IsEntityDetected<public>:logic

        @doc("The events of every detection of the same entity, including this one.")
        EntityEvents<public>:[]sense_detection_event

    @doc("Returns a copy of `Existing` with `ShouldRetain` set to `InShouldRetain`.")
    @available{MinUploadedAtFNVersion := 4420}
    MakeRetentionDecision<public>(Existing:retention_decision, InShouldRetain:logic)<computes>:retention_decision =
        retention_decision:
            Event := Existing.Event
            SecondsSinceDetection := Existing.SecondsSinceDetection
            ShouldRetain := InShouldRetain
            IsEntityDetected := Existing.IsEntityDetected
            EntityEvents := Existing.EntityEvents

    @doc("Keeps a lost detection for `Seconds` if its event is one of `SenseEventTypes`. Detections of other event types pass through unchanged.")
    @available{MinUploadedAtFNVersion := 4420}
    basic_retention_modifier<public> := class<concrete>(modifier(retention_decision)):
        @doc("The event types this modifier applies to, including their subtypes. When empty, the default, it applies to every event.")
        SenseEventTypes<public>:[]castable_subtype(sense_detection_event) = array{}

        @doc("How long, in seconds, a lost detection is kept. The default of `0.0`, or anything less, keeps nothing.")
        @editable_number(float):
            MinValue := option{0.0}
        Seconds<public>:float = 0.0

        @doc("Returns `Decision` kept while it has been lost for less than `Seconds`, if this modifier applies to its event. Otherwise returns `Decision` unchanged.")
        Evaluate<override>(Decision:retention_decision)<reads>:retention_decision =
            if (AppliesTo[Decision.Event]):
                MakeRetentionDecision(Decision, if (Decision.SecondsSinceDetection < Seconds) then true else false)
            else:
                Decision

        # Succeeds if `Event` is one of `SenseEventTypes`, or if `SenseEventTypes` is empty.
        AppliesTo<private>(Event:sense_detection_event)<reads><decides>:void =
            if (SenseEventTypes.Length > 0):
                Matching := for (SenseEventType : SenseEventTypes, SenseEventType[Event]) { SenseEventType }
                Matching.Length > 0

    @doc("Remembers what an entity has detected, from any sense, for other code to read and change.\n{
        }Each detection is one `sense_detection_event` instance. It is kept while it is detected, and after it is lost for as long as the retention modifiers keep it.\n{
        }How detections are recorded and how the modifiers are applied is up to the implementation.")
    @available{MinUploadedAtFNVersion := 4420}
    awareness_interface<public> := interface:
        @doc("Signaled when a detection begins. Sends the detection's `sense_detection_event`.\n{
            }Not signaled for an `Instant` event, which is never detected.")
        BeginDetectEvent<public>:listenable(sense_detection_event)

        @doc("Signaled when a detection is lost. Sends the detection's `sense_detection_event`.\n{
            }The detection stays known until it is forgotten.")
        EndDetectEvent<public>:listenable(sense_detection_event)

        @doc("Signaled when a detection is forgotten. Sends the detection's `sense_detection_event`.")
        ForgetDetectEvent<public>:listenable(sense_detection_event)

        @doc("Signaled when the last detection of an entity is forgotten and the entity is no longer known. Sends the `entity_handle` of the entity.")
        ForgetEntityEvent<public>:listenable(entity_handle)

        @doc("Returns every known entity, whether it is still detected or kept by a retention modifier, in no particular order.")
        GetKnownEntities<public>()<reads>:[]entity_handle

        @doc("Returns the event of each detection of `Subject`, in no particular order.\n{
            }Returns an empty array if `Subject` is not known.")
        GetSenseEvents<public>(Subject:entity)<reads>:[]sense_detection_event

        @doc("Succeeds if `Subject` is known, whether it is still detected or kept by a retention modifier. Fails if `Subject` is not known.")
        IsAwareOf<public>(Subject:entity)<reads><decides>:void

        @doc("Forgets every detection of `Subject`.\n{
            }A sense that still detects `Subject` does not report it again until that detection ends and a new one begins.\n{
            }Signals `EndDetectEvent` for each detection that was detected, `ForgetDetectEvent` for each detection, and `ForgetEntityEvent`.")
        Forget<public>(Subject:entity)<transacts>:void

        @doc("Forgets every detection. Signals `EndDetectEvent` for each detection that was detected, `ForgetDetectEvent` for each detection, and `ForgetEntityEvent` for each entity.")
        ForgetAll<public>()<transacts>:void

        @doc("The retention modifiers, in the order they are evaluated.")
        RetentionModifierStack<public>:modifier_stack(retention_decision)

    # Record a change in the awareness component on Receiver for the Rewind Debugger. Kind is 0 received, 1 began, 2 ended or 3 forgot;
    # Sense is 0 sight, 1 hearing, 2 touch or -1 for any other sense.
    @available{MinUploadedAtFNVersion := 4430}
    TraceAwarenessEvent<native><internal>(Receiver:entity, Event:scene_event, DetectedEntity:entity, Kind:int, Sense:int, State:sense_detection_state)<transacts>:void

    # Record that the awareness component on Receiver no longer knows Subject.
    @available{MinUploadedAtFNVersion := 4430}
    TraceAwarenessForgetEntity<native><internal>(Receiver:entity, Subject:entity)<transacts>:void

    # Record that the awareness component on Receiver dropped every record without signals.
    @available{MinUploadedAtFNVersion := 4430}
    TraceAwarenessReset<native><internal>(Receiver:entity)<transacts>:void

    # One detection and when it was lost.
    @available{MinUploadedAtFNVersion := 4420}
    awareness_record<internal> := class<internal>:
        # The event instance that identifies this detection.
        Event<internal>:sense_detection_event
        # Whether the last delivery of `Event` was `Active`. The sense changes the instance before delivering it again, so the instance cannot tell.
        var Detected<internal>:logic
        # When the detection was lost, in `GetTime` seconds. Unset while it is detected.
        var EndTime<internal>:?float = false

        # Returns the seconds between `EndTime` and `Now`, or `0.0` while the detection is detected.
        GetSecondsSinceDetection<internal>(Now:float)<reads>:float =
            if (End := EndTime?) then Now - End else 0.0

    @doc("Connects a sight detector to a `basic_awareness_component`, with a filter for its events.\n{
        }Derive from it and override `Filter` to choose which events reach the component.")
    @available{MinUploadedAtFNVersion := 4420}
    sight_awareness_source<public> := class<concrete>:
        @doc("The detector to subscribe to. Used by the default `GetDetectors`.")
        @editable
        Detector<public>:?sight_detector_component = false

        @doc("Returns the sight detectors to subscribe `Receiver` to when its awareness component begins simulating.\n{
            }The default returns `Detector` if it is set, otherwise the `sight_detector_component` on `Receiver`, otherwise nothing.\n{
            }Override it to find detectors somewhere else, such as on a parent, a sibling or a descendant entity. It runs once, when the awareness component begins simulating: a detector added later is not found.")
        @available{MinUploadedAtFNVersion := 4430}
        GetDetectors<public>(Receiver:entity)<transacts>:[]sight_detector_component =
            if (Set := Detector?) then array{Set}
            else if (SightDetectorComponent := Receiver.GetComponent[sight_detector_component]) then array{SightDetectorComponent}
            else array{}

        @doc("Succeeds if `Event` should reach the awareness component. Fails if it should be dropped. The default accepts every event.")
        Filter<public>(Event:sight_detection_event)<decides><reads>:void = true?

    @doc("Connects a hearing detector to a `basic_awareness_component`, with a filter for its events.\n{
        }Derive from it and override `Filter` to choose which events reach the component.")
    @available{MinUploadedAtFNVersion := 4420}
    hearing_awareness_source<public> := class<concrete>:
        @doc("The detector to subscribe to. Used by the default `GetDetectors`.")
        @editable
        Detector<public>:?hearing_detector_component = false

        @doc("Returns the hearing detectors to subscribe `Receiver` to when its awareness component begins simulating.\n{
            }The default returns `Detector` if it is set, otherwise the `hearing_detector_component` on `Receiver`, otherwise nothing.\n{
            }Override it to find detectors somewhere else, such as on a parent, a sibling or a descendant entity. It runs once, when the awareness component begins simulating: a detector added later is not found.")
        @available{MinUploadedAtFNVersion := 4430}
        GetDetectors<public>(Receiver:entity)<transacts>:[]hearing_detector_component =
            if (Set := Detector?) then array{Set}
            else if (HearingDetectorComponent := Receiver.GetComponent[hearing_detector_component]) then array{HearingDetectorComponent}
            else array{}

        @doc("Succeeds if `Event` should reach the awareness component. Fails if it should be dropped. The default accepts every event.")
        Filter<public>(Event:hearing_detection_event)<decides><reads>:void = true?

    # Touch sources are disabled while touch perception is experimental.
    # @doc("Connects a touch detector to a `basic_awareness_component`, with a filter for its events.\n{
    #     }Derive from it and override `Filter` to choose which events reach the component.")
    # @available{MinUploadedAtFNVersion := 4420}
    # touch_awareness_source<public> := class<concrete>:
    #     @doc("The detector to subscribe to. If unset, the awareness component uses the `touch_detector_component` on its own entity, or skips this source if there is none.")
    #     @editable
    #     Detector<public>:?touch_detector_component = false

    #     @doc("Succeeds if `Event` should reach the awareness component. Fails if it should be dropped. The default accepts every event.")
    #     Filter<public>(Event:touch_detection_event)<decides><reads>:void = true?

    @doc("An awareness component for the sight and hearing senses in `/Verse.org/Perception`.\n{
        }It subscribes to the detectors of each of its sources with that source's filter, and records every `sense_detection_event` that reaches its entity.\n{
        }A lost detection is kept only while its retention modifiers keep it.")
    @available{MinUploadedAtFNVersion := 4420}
    basic_awareness_component<public> := class<final_super>(component, awareness_interface):
        @doc("The sight detectors this component subscribes to when the entity starts simulating, each with its own filter.")
        @editable
        SightSources<public>:[]sight_awareness_source = array{}

        @doc("The hearing detectors this component subscribes to when the entity starts simulating, each with its own filter.")
        @editable
        HearingSources<public>:[]hearing_awareness_source = array{}

        # Touch sources are disabled while touch perception is experimental.
        # @doc("The touch detectors this component subscribes to when the entity starts simulating, each with its own filter.")
        # @editable
        # TouchSources<public>:[]touch_awareness_source = array{}

        @doc("Whether a recorded event stops propagating. When `false`, the event also reaches other components and child entities.")
        @editable
        ShouldConsume<public>:logic = true

        @doc("How often, in seconds, the retention modifiers are applied to lost detections. A lost detection they no longer keep is forgotten.\n{
            }Values below `0.01` are clamped to `0.01`.")
        @editable_number(float):
            MinValue := option{0.01}
        EvaluateInterval<public>:float = 0.25

        RetentionModifierStack<override>:modifier_stack(retention_decision) = modifier_stack(retention_decision){}

        # Signaled by `Store` and exposed through `BeginDetectEvent`.
        BeginDetectSignal<private><final>:event(sense_detection_event) = event(sense_detection_event){}
        # Signaled by `Store` and `Flush` and exposed through `EndDetectEvent`.
        EndDetectSignal<private><final>:event(sense_detection_event) = event(sense_detection_event){}
        # Signaled by `Reevaluate` and `Flush` and exposed through `ForgetDetectEvent`.
        ForgetDetectSignal<private><final>:event(sense_detection_event) = event(sense_detection_event){}
        # Signaled by `Reevaluate` and `Flush` and exposed through `ForgetEntityEvent`.
        ForgetEntitySignal<private><final>:event(entity_handle) = event(entity_handle){}

        BeginDetectEvent<override>:listenable(sense_detection_event) = MakeProxyListenable(BeginDetectSignal)

        EndDetectEvent<override>:listenable(sense_detection_event) = MakeProxyListenable(EndDetectSignal)

        ForgetDetectEvent<override>:listenable(sense_detection_event) = MakeProxyListenable(ForgetDetectSignal)

        ForgetEntityEvent<override>:listenable(entity_handle) = MakeProxyListenable(ForgetEntitySignal)

        # One record per detection, keyed by the event instance that identifies it.
        var<private> Records:[sense_detection_event]awareness_record = map{}
        # Detections a transaction forgot while they were detected, signaled by the next `Flush`.
        var<private> DeferredEnded:[]sense_detection_event = array{}
        # Detections a transaction forgot, signaled by the next `Flush`.
        var<private> DeferredForgotten:[]sense_detection_event = array{}
        # Entities a transaction stopped knowing, signaled by the next `Flush`.
        var<private> DeferredEntities:[]entity_handle = array{}
        # The detector subscriptions made when simulation begins and cancelled when it ends.
        var<private> Subscriptions:[]cancelable = array{}

        GetKnownEntities<override>()<reads>:[]entity_handle =
            Handles := for (Entry : Records) { Entry.Event.DetectedEntity }
            for (Index -> Handle : Handles, not AppearsBefore[Handles, Index, Handle]) { Handle }

        GetSenseEvents<override>(Subject:entity)<reads>:[]sense_detection_event =
            for (Entry : Records, Entry.Event.DetectedEntity.Entity = option{Subject}):
                Entry.Event

        IsAwareOf<override>(Subject:entity)<reads><decides>:void =
            GetSenseEvents(Subject).Length > 0

        # The signals are sent on the next evaluation, because signaling cannot be rolled back.
        Forget<override>(Subject:entity)<transacts>:void =
            Before := GetKnownEntities()
            var Rest:[sense_detection_event]awareness_record = map{}
            for (Key -> Entry : Records):
                if (Entry.Event.DetectedEntity.Entity = option{Subject}):
                    DeferForgotten(Entry)
                else if (set Rest[Key] = Entry) {}
            set Records = Rest
            DeferEntities(Before)

        # The signals are sent on the next evaluation, because signaling cannot be rolled back.
        ForgetAll<override>()<transacts>:void =
            Before := GetKnownEntities()
            for (Entry : Records):
                DeferForgotten(Entry)
            set Records = map{}
            DeferEntities(Before)

        # Records a `sense_detection_event`, and stops it propagating when `ShouldConsume` is set.
        OnReceive<override>(SceneEvent:scene_event):logic =
            if (Event := sense_detection_event[SceneEvent]):
                Store(Event)
                if (ShouldConsume?):
                    return true
            (super:)OnReceive(SceneEvent)

        # Detectors keep their subscriptions across a simulation, so they are cancelled at the end and made again on the next begin.
        OnBeginSimulation<override>():void =
            (super:)OnBeginSimulation()
            set TraceHook = option{awareness_trace_hook{Owner := Self, Awareness := Self}}
            var Made:[]cancelable = array{}
            for (Source : SightSources, Detector : Source.GetDetectors(Entity)):
                set Made += array{Detector.Subscribe(Entity, Source.Filter)}
            for (Source : HearingSources, Detector : Source.GetDetectors(Entity)):
                set Made += array{Detector.Subscribe(Entity, Source.Filter)}
            # Touch sources are disabled while touch perception is experimental.
            # for (Source : TouchSources, Detector := Source.Detector? or Entity.GetComponent[touch_detector_component]):
            #     set Made += array{Detector.Subscribe(Entity, Source.Filter)}
            set Subscriptions = Made

        # Each pass applies the retention modifiers to lost detections and signals what a transaction deferred.
        OnSimulate<override>()<suspends>:void =
            loop:
                Sleep(Max(EvaluateInterval, 0.01))
                Reevaluate()
                Flush()

        # Once the subscriptions are cancelled no `Inactive` can reach a record, so nothing is kept across a simulation.
        OnEndSimulation<override>():void =
            for (Subscription : Subscriptions):
                Subscription.Cancel()
            set Subscriptions = array{}
            # Signals what a committed `Forget` or `ForgetAll` deferred before the records are dropped.
            Flush()
            if (IsTraceRecording[]):
                TraceAwarenessReset(Entity)
            set Records = map{}
            (super:)OnEndSimulation()

        # Queues the signals for a detection this transaction forgot, for `Flush` to send. Signaling cannot be rolled back.
        DeferForgotten<private>(Entry:awareness_record)<transacts>:void =
            if (Entry.Detected?):
                set DeferredEnded += array{Entry.Event}
            set DeferredForgotten += array{Entry.Event}

        # Queues the entities this transaction stopped knowing, for `Flush` to signal.
        DeferEntities<private>(Before:[]entity_handle)<transacts>:void =
            After := GetKnownEntities()
            for (Subject : Before, not Contains[After, Subject], not Contains[DeferredEntities, Subject]):
                set DeferredEntities += array{Subject}

        # Sends the deferred signals in order: `EndDetectEvent`, `ForgetDetectEvent`, then `ForgetEntityEvent` for each entity that is still not known.
        Flush<private>():void =
            Ended := DeferredEnded
            Forgotten := DeferredForgotten
            Entities := DeferredEntities
            set DeferredEnded = array{}
            set DeferredForgotten = array{}
            set DeferredEntities = array{}
            for (Event : Ended):
                if (IsTraceRecording[]):
                    TraceEvent(Event, 2)
                EndDetectSignal.Signal(Event)
            for (Event : Forgotten):
                if (IsTraceRecording[]):
                    TraceEvent(Event, 3)
                ForgetDetectSignal.Signal(Event)
            for (Subject : Entities, not IsHeld[Subject]):
                if (IsTraceRecording[]):
                    TraceForgetEntity(Subject)
                ForgetEntitySignal.Signal(Subject)

        # Succeeds if a handle before `Index` in `Handles` refers to the same entity as `Subject`.
        AppearsBefore<private>(Handles:[]entity_handle, Index:int, Subject:entity_handle)<reads><decides>:void =
            Matching := for (Earlier -> Other : Handles, Earlier < Index, Other.Entity = Subject.Entity) { Other }
            Matching.Length > 0

        # Handles are not comparable, so two handles are the same subject when they refer to the same entity.
        Contains<private>(Entities:[]entity_handle, Subject:entity_handle)<reads><decides>:void =
            Matching := for (Other : Entities, Other.Entity = Subject.Entity) { Other }
            Matching.Length > 0

        # Succeeds if any record refers to the same entity as `Subject`.
        IsHeld<private>(Subject:entity_handle)<reads><decides>:void =
            Matching := for (Entry : Records, Entry.Event.DetectedEntity.Entity = Subject.Entity) { Entry }
            Matching.Length > 0

        # Succeeds if the retention modifiers, run in order from a decision of not kept, keep a lost detection.
        IsRetained<private>(Event:sense_detection_event, SecondsSinceDetection:float, IsEntityDetected:logic, EntityEvents:[]sense_detection_event)<transacts><decides>:void =
            Initial:retention_decision = retention_decision:
                Event := Event
                SecondsSinceDetection := SecondsSinceDetection
                ShouldRetain := false
                IsEntityDetected := IsEntityDetected
                EntityEvents := EntityEvents
            RetentionModifierStack.Evaluate(Initial).ShouldRetain?

        # Records `Event` and signals the detections that began or were lost.
        # An `Inactive` for an instance with no record is ignored.
        Store<private>(Event:sense_detection_event):void =
            Flush()
            if (IsTraceRecording[]):
                TraceEvent(Event, 0)
            IsActive := if (Event.DetectionState = sense_detection_state.Active) then true else false
            if (Existing := Records[Event]):
                if (IsActive?):
                    if (not Existing.Detected?):
                        set Existing.Detected = true
                        set Existing.EndTime = false
                        if (IsTraceRecording[]):
                            TraceEvent(Event, 1)
                        BeginDetectSignal.Signal(Event)
                else if (Existing.Detected?):
                    set Existing.Detected = false
                    set Existing.EndTime = option{GetTime()}
                    if (IsTraceRecording[]):
                        TraceEvent(Event, 2)
                    EndDetectSignal.Signal(Event)
            else if (Event.DetectionState <> sense_detection_state.Inactive):
                EndTime:?float = if (IsActive?) then false else option{GetTime()}
                if (set Records[Event] = awareness_record{Event := Event, Detected := IsActive, EndTime := EndTime}) {}
                if (IsActive?):
                    if (IsTraceRecording[]):
                        TraceEvent(Event, 1)
                    BeginDetectSignal.Signal(Event)

        # Records each record as detected or retained, so a recording that starts mid-game shows what the component knows.
        # Answers the Rewind Debugger's baseline request for this component.
        @available{MinUploadedAtFNVersion := 4430}
        var TraceHook<private>:?awareness_trace_hook = false

        # Succeeds while a Rewind Debugger recording runs.
        IsTraceRecording<private>()<reads><decides>:void = TraceHook?.Recording?

        # Records every stored event, as begun while it is still detected and as ended once it is not.
        WriteTraceBaseline<internal>()<transacts>:void =
            for (Entry : Records):
                TraceEvent(Entry.Event, if (Entry.Detected?) then 1 else 2)

        # Records Kind for Event in a Rewind Debugger recording, numbered as `TraceAwarenessEvent` takes it. Callers check `IsTraceRecording` first.
        TraceEvent<private>(Event:sense_detection_event, Kind:int)<transacts>:void =
            if (Detected := Event.DetectedEntity.Entity?):
                TraceAwarenessEvent(Entity, Event, Detected, Kind, GetTraceSense(Event), Event.DetectionState)

        # Records that the component no longer knows Subject.
        TraceForgetEntity<private>(Subject:entity_handle)<transacts>:void =
            if (Forgotten := Subject.Entity?):
                TraceAwarenessForgetEntity(Entity, Forgotten)

        # The sense number `TraceAwarenessEvent` takes for Event.
        GetTraceSense<private>(Event:sense_detection_event)<reads>:int =
            if (sight_detection_event[Event]) then 0 else if (hearing_detection_event[Event]) then 1 else -1

        # Seconds on the simulation clock. Every time the component stores or compares comes from here.
        GetTime<private>()<transacts>:float = GetSimulationElapsedTime()

        # Drops each lost detection the modifiers do not keep, entity by entity, and signals `ForgetDetectEvent` for it and `ForgetEntityEvent` for entities left with none.
        Reevaluate<private>():void =
            # Only lost detections can be forgotten, so if there are none there is nothing to do.
            Lost := for (Entry : Records, not Entry.Detected?) { Entry }
            if (Lost.Length = 0):
                return
            Now := GetTime()
            Before := GetKnownEntities()
            var Kept:[sense_detection_event]awareness_record = map{}
            var Dropped:[]sense_detection_event = array{}
            for (Subject : Before):
                Entries := for (Entry : Records, Entry.Event.DetectedEntity.Entity = Subject.Entity) { Entry }
                EntityEvents := for (Entry : Entries) { Entry.Event }
                DetectedEntries := for (Entry : Entries, Entry.Detected?) { Entry }
                IsEntityDetected := if (DetectedEntries.Length > 0) then true else false
                for (Entry : Entries):
                    if (Entry.Detected?):
                        if (set Kept[Entry.Event] = Entry) {}
                    else if (IsRetained[Entry.Event, Entry.GetSecondsSinceDetection(Now), IsEntityDetected, EntityEvents]):
                        if (set Kept[Entry.Event] = Entry) {}
                    else:
                        set Dropped += array{Entry.Event}
            set Records = Kept
            for (Event : Dropped):
                if (IsTraceRecording[]):
                    TraceEvent(Event, 3)
                ForgetDetectSignal.Signal(Event)
            After := GetKnownEntities()
            for (Subject : Before, not Contains[After, Subject]):
                if (IsTraceRecording[]):
                    TraceForgetEntity(Subject)
                ForgetEntitySignal.Signal(Subject)

    # Writes an awareness component's baseline for the Rewind Debugger.
    @available{MinUploadedAtFNVersion := 4430}
    awareness_trace_hook<internal> := class(perception_trace_hook):
        # The component whose records this writes.
        Awareness<internal>:basic_awareness_component

        WriteTraceBaseline<override>()<transacts>:void = Awareness.WriteTraceBaseline()
