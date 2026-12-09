# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@available{MinUploadedAtFNVersion := 4310}
Perception<public> := module:
    @doc("Common fields on every sense detection event.")
    @available{MinUploadedAtFNVersion := 4420}
    sense_detection_event<public> := class<castable><unique>(scene_event):
        @doc("The entity this perception attributes to.")
        DetectedEntity<public>:entity_handle

        @doc("Whether this event begins, ends, or is a single instant detection.\n{
            }When a detection ends, the sense sends the same instance again with this set to `Inactive`. The instance identifies the detection.")
        var<protected> DetectionState<public>:sense_detection_state

        # Lets the built-in detectors, which do not derive from the event, end the detection this instance identifies.
        SetDetectionState<internal>(State:sense_detection_state)<transacts>:void =
            set DetectionState = State

    @doc("A sense that holds subscriptions, able to drop one by id. Implemented by each detector so the shared cancelable can retire a subscription without knowing the sense's filter or event types.")
    @available{MinUploadedAtFNVersion := 4300}
    sense_subscription_host<internal> := interface:
        @doc("Drop the subscription with this id. Dropping one that is already gone is a no-op.")
        RemoveSubscriptionById<internal>(Id:int)<transacts>:void

    @doc("One receiver's subscription to a sense. Parameterised on the sense's own filter type, so each sense keeps a filter strongly typed to its own event rather than sharing one that would have to be cast.")
    @available{MinUploadedAtFNVersion := 4300}
    sense_subscription<internal>(filter:type) := class:
        @doc("Identifies this subscription for removal.")
        Id<internal>:int
        @doc("Entity the event is delivered to, via SendDown.")
        Receiver<internal>:entity
        @doc("Decides whether this receiver gets a given event.")
        Filter<internal>:filter

    @doc("Handle returned from a sense's Subscribe. Cancelling retires the subscription, and on the last subscriber the sense tears down whatever it wired to feed itself. Shared across senses because cancelling needs only the id, not the typed subscription.")
    @available{MinUploadedAtFNVersion := 4300}
    sense_cancelable<internal> := class(cancelable):
        @doc("The sense holding the subscription.")
        Host<internal>:sense_subscription_host
        @doc("Id of the subscription this handle retires.")
        Id<internal>:int
        Cancel<override>()<transacts>:void =
            Host.RemoveSubscriptionById(Id)

    @doc("Detection lifecycle stage carried on every perception event.")
    @available{MinUploadedAtFNVersion := 4420}
    sense_detection_state<public><native> := enum<open>:
        @doc("Continuous detection begins.")
        Active,
        @doc("Continuous detection ends.")
        Inactive,
        @doc("A single fire-and-done detection with no begin/end pairing.")
        Instant
