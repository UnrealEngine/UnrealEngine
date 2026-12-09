# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/Simulation }

@doc("Entity client streaming modes")
entity_streaming_policy<native><public> := enum:
    @doc("Entity will be spatially loaded.")
    Spatial,

    @doc("Entity will be non-spatially loaded.")
    NonSpatial,

    @doc("Entity will be always loaded.")
    Persistent

@doc("Child entities client streaming modes")
children_streaming_policy<native><public> := enum:
    @doc("Child entities are loaded atomically with their parent.")
    Atomic,
    
    @doc("Child entities are loaded independently from their parent.")
    Discrete

@experimental
streaming_component<native><epic_internal> := class<final_super>(component):

    @doc("Determines how the entity will be streamed on clients with regards to its parent.")
    @editable
    EntityStreamingPolicy<epic_internal><native>:?entity_streaming_policy = false

    @doc("Determines how the entity will stream its children on clients.")
    @editable
    ChildrenStreamingPolicy<epic_internal><native>:?children_streaming_policy = false

    @doc("Determines the streaming distance at which the entity will be loaded on clients, in meters.")
    @editable
    StreamingDistance<epic_internal><native>:?float = false

    @doc("The streaming filters of the entity. The entity and its children are only loaded while any of these filters allows it, and the filters of the entities above it allow it. Empty: the entity adds no filter.")
    @editable
    Filters<epic_internal><native>:[]concrete_subtype(streaming_filter) = array{}