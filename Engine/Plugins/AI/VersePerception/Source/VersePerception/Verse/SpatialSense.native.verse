# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@available{MinUploadedAtFNVersion := 4310}
Perception<public> := module:
    @doc("Paired with a `spatial_sense_detector`, implement this interface on a `component` to mark it as a sense emitter.\n{
        }Emits as a point at the entity's transform. A `mesh_component` can be added to the entity to define an emission volume.\n{
        }An emitter is detected when either an emitter is inside a detector's volume or a detector is inside an emitter's volume.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    spatial_sense_emitter<public><native> := interface:
        @doc("Enrolls this emitter in the spatial perception system so detectors can find it. Fails if the implementer is not a `component`, or is already enrolled. Cancel the returned cancelable to unenroll.")
        RegisterEmitter<public><final>()<decides><transacts>:cancelable =
            component[Self]
            RegisterSpatialEmitter(Self)?
            spatial_emitter_registration{Emitter := Self}

    @doc("Paired with a `spatial_sense_emitter`, implement this interface on a `component` to mark it as a sense detector. Detects from a point at the entity's transform.\n{
        }A `mesh_component` can be added to the entity to define a detection volume.\n{
        }A detector detects a sense when either an emitter is inside a detector's volume or a detector is inside an emitter's volume.\n{
        }On detection, `OnSpatialChange` is invoked.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    spatial_sense_detector<public><native> := interface:
        @doc("The emitter type this detector pairs with.")
        EmitterType<public>:castable_subtype(spatial_sense_emitter)

        @doc("Enrolls this detector in the perception system so it can perceive emitters. Fails if the implementer is not a `component`, or is already enrolled. Cancel the returned cancelable to unenroll.")
        RegisterDetector<public><final>()<decides><transacts>:cancelable =
            component[Self]
            RegisterSpatialDetector(Self, EmitterType)?
            spatial_detector_registration{Detector := Self}

        @doc("Fires on overlap changes between this detector and a paired emitter.")
        OnSpatialChange<protected><native_callable>(Emitter:spatial_sense_emitter, State:sense_detection_state)<transacts>:void = {}

    @doc("Handle returned from spatial_sense_emitter.RegisterEmitter. Cancelling unregisters the emitter from the broadphase exactly once.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    spatial_emitter_registration<internal> := class(cancelable):
        Emitter<internal>:spatial_sense_emitter
        var Active<private>:logic = true

        Cancel<override>()<transacts>:void =
            if (Active?):
                set Active = false
                UnregisterSpatialEmitter(Emitter)

    @doc("Handle returned from spatial_sense_detector.RegisterDetector. Cancelling unregisters the detector from the broadphase exactly once.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    spatial_detector_registration<internal> := class(cancelable):
        Detector<internal>:spatial_sense_detector
        var Active<private>:logic = true

        Cancel<override>()<transacts>:void =
            if (Active?):
                set Active = false
                UnregisterSpatialDetector(Detector)

    # Native seam: internal free functions bound to the plugin.

    @doc("Add this emitter to the world broadphase. Called by spatial_sense_emitter.RegisterEmitter. False if it is already enrolled or the world has no registry.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    RegisterSpatialEmitter<native><internal>(Emitter:spatial_sense_emitter)<transacts>:logic

    @doc("Remove this emitter from the world broadphase. Called by the emitter's registration handle on Cancel.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    UnregisterSpatialEmitter<native><internal>(Emitter:spatial_sense_emitter)<transacts>:void

    @doc("Add this detector to the world broadphase, matching emitters whose runtime type is a subtype of EmitterType. Called by spatial_sense_detector.RegisterDetector. False if it is already enrolled or the world has no registry.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    RegisterSpatialDetector<native><internal>(Detector:spatial_sense_detector, EmitterType:castable_subtype(spatial_sense_emitter))<transacts>:logic

    @doc("Remove this detector from the world broadphase. Called by the detector's registration handle on Cancel.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    UnregisterSpatialDetector<native><internal>(Detector:spatial_sense_detector)<transacts>:void

    @doc("Return the detector components currently overlapping this emitter, computed on demand from the emitter's entity geometry and matched by emitter type and simulation. Overlap is the same volume-versus-point test the passive sweep uses: the emitter's transform point inside the detector's mesh volume, or the detector's transform point inside the emitter's mesh volume. The emitter need NOT be registered: active emission (a sound Emit) does not depend on passive broadphase residency. Each element is a concrete detector component the sense downcasts to its own detector type.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    QueryDetectorOverlaps<native><internal>(Emitter:spatial_sense_emitter)<transacts>:[]component

    @doc("Return the emitter components currently overlapping this detector after the most recent sweep. A sense's Subscribe uses this to backfill Active events for emitters already in range when a receiver subscribes. Each element is a concrete emitter component the sense downcasts to its own emitter type.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    GetDetectorOverlaps<native><internal>(Detector:spatial_sense_detector)<transacts>:[]component

    @doc("Run one refresh + sweep + dispatch across the world's whole broadphase immediately, instead of waiting for the next tick. Detector selects which world to step; the step itself is GLOBAL, not scoped to that detector. FOR TESTS ONLY: it exists so a test can drive a deterministic sweep rather than sleeping for a tick, and nothing in shipping content should call it.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    ForceRefreshAndSweep<native><epic_internal>(Detector:spatial_sense_detector)<transacts>:void

    @doc("Number of emitters whose geometry overlaps this detector as of the most recent sweep. This is computed geometry, which can be ahead of what dispatch has delivered, so it is NOT a count of delivered Active events. FOR TESTS ONLY: content receives overlap through OnSpatialChange, and GetDetectorOverlaps returns the overlapping emitters themselves.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    GetDetectorOverlapCount<native><epic_internal>(Detector:spatial_sense_detector)<transacts>:int

    @doc("Number of detectors an emission from this emitter would reach right now, computed on demand rather than from the last sweep. FOR TESTS ONLY: it exists so a test can assert on the on-demand query path, which content reaches only indirectly through a sense's own Emit.\n{
        }Distinct from GetDetectorOverlapCount, which reports a detector's swept residency: this one answers the emission question, and the two can legitimately differ for an emitter that is not enrolled in the broadphase.")
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    QueryDetectorOverlapCount<native><epic_internal>(Emitter:spatial_sense_emitter)<transacts>:int

    @doc("Raise a detector's dispatch-queue wake event so its OnSimulate drain loop resumes. Declared <reads> so a transactional producer may call it: event.Signal carries no_rollback and is illegal from <transacts>, so the native body performs the Signal outside the effect checker's view.")
    @experimental
    @available{MinUploadedAtFNVersion := 4300}
    SignalWake<native><internal>(Wake:event())<reads>:void

    @doc("Tell the engine noise bridge this enrolled detector can receive engine noises. Called by hearing_detector_component when it enrolls.")
    @experimental
    @available{MinUploadedAtFNVersion := 4400}
    ListenForEngineNoises<native><internal>(Detector:hearing_detector_component)<transacts>:void

    @doc("Tell the engine noise bridge this detector no longer receives engine noises. Called by hearing_detector_component when it leaves the broadphase.")
    @experimental
    @available{MinUploadedAtFNVersion := 4400}
    StopListeningForEngineNoises<native><internal>(Detector:hearing_detector_component)<transacts>:void

    # Add this emitter to the sight sense as a perceivable target. Called by `sight_emitter_component.RegisterEmitter`.
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    RegisterSightEmitter<native><internal>(Emitter:sight_emitter_component)<transacts>:logic

    # Remove this emitter from the sight sense. Called by the emitter's registration handle on Cancel.
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    UnregisterSightEmitter<native><internal>(Emitter:sight_emitter_component)<transacts>:void

    # Add this detector to the sight sense. Called by `sight_detector_component.RegisterDetector`.
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    RegisterSightDetector<native><internal>(Detector:sight_detector_component)<transacts>:logic

    # Remove this detector from the sight sense. Called by the detector's registration handle on Cancel.
    @experimental
    @available{MinUploadedAtFNVersion := 4310}
    UnregisterSightDetector<native><internal>(Detector:sight_detector_component)<transacts>:void
