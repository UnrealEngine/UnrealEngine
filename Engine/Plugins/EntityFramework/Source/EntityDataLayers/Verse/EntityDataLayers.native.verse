# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Scene Graph data layers.
# A data layer is a streaming filter (/Verse.org/SceneGraph streaming_filter) with a state that Verse computes: an entity
# lists layers as the filters of its streaming_component, and is only loaded while any of the layers it lists is, and the
# layers of the entities above it allow it. Entity streaming knows nothing about data layers: this module sets the filter states.
# A data layer's identity is its Verse class. No layer asset. The runtime creates one instance per concrete layer
# class per world, the first time the world's layer runtime starts.
# Layers are decided where Verse runs with authority: on a server, or in a standalone world. Never on a client.
# These are native types implemented in C++ (Private/EntityDataLayersSubsystem.cpp).

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SceneGraph }

# Unloaded: the cells of the layer are filtered out. Loaded: they may load, but are not initialized. Activated: the
# layer does not restrict them.
data_layer_state<native><epic_internal> := enum{Unloaded, Loaded, Activated}

# Base of every layer. GetState must not depend on any entity.
# <computes> is not inherited, so every layer class restates it.
data_layer<native><epic_internal> := class<abstract><computes>(streaming_filter):
    # Current state.
    GetState<epic_internal>()<reads>:data_layer_state = data_layer_state.Unloaded
    # Returns when the state might have changed.
    WaitForChange<epic_internal>()<suspends>:void = WaitForDataLayerChange()

# Layer driven by gameplay (light world / dark world): the state last set with SetDataLayerState.
gameplay_data_layer<native><epic_internal> := class<abstract><computes>(data_layer):
    # State the layer starts in when the world's data layer runtime discovers it, before any SetDataLayerState call.
    InitialState<native><epic_internal>:data_layer_state = data_layer_state.Unloaded
    GetState<override>()<reads>:data_layer_state = GetGameplayDataLayerState(Self)
    WaitForChange<override>()<suspends>:void = WaitForDataLayerChange()

# Active when any of Layers is (state = max of the listed layers' states). A named group of layers: entities can also list
# several layers themselves, but a group is edited in one place, and gives one set of cells whoever lists it.
# Layers is subtype, not concrete_subtype (sketch lines 32-33).
any_data_layer<native><epic_internal> := class<abstract><computes>(data_layer):
    Layers<native><epic_internal>:[]subtype(data_layer) = array{}
    GetState<override>()<reads>:data_layer_state = GetMaxDataLayerState(Layers)
    WaitForChange<override>()<suspends>:void = WaitForDataLayerChange()

# Active when all of Layers are (state = min of the listed layers' states; Unloaded without a layer). For one entity
# that needs several layers at once: the list of an entity is an "any of", and only nesting entities gives an "all of".
all_data_layer<native><epic_internal> := class<abstract><computes>(data_layer):
    Layers<native><epic_internal>:[]subtype(data_layer) = array{}
    GetState<override>()<reads>:data_layer_state = GetMinDataLayerState(Layers)
    WaitForChange<override>()<suspends>:void = WaitForDataLayerChange()

# Sets the state of a gameplay layer, identified by its class. Does nothing on a client, which has no layer runtime.
# Prototype limitation: there is one runtime per process, so in a play-in-editor session that runs a server and
# clients in one process, a call made by a client reaches the server's runtime.
SetDataLayerState<native><epic_internal>(Layer:concrete_subtype(gameplay_data_layer), State:data_layer_state)<transacts>:void

# The state the runtime's store currently holds for a layer class (what the decision code uses).
GetDataLayerState<native><epic_internal>(Layer:subtype(data_layer))<reads>:data_layer_state

# ---- Internal plumbing between the Verse layer behaviors and the native store. ----

GetGameplayDataLayerState<native><epic_internal>(Layer:gameplay_data_layer)<reads>:data_layer_state

# Incremented by the native side whenever a layer state changes.
GetDataLayerEpoch<native><epic_internal>()<reads>:int

# Prototype stand-in for a native awaitable: returns once the epoch has moved and then stayed still for two frames,
# so a combined layer evaluates after every layer that reacted to the same cause (one event can change two layers
# on different frames) has reported, and never sees a half-updated set.
WaitForDataLayerChange<epic_internal>()<suspends>:void =
    Start := GetDataLayerEpoch()
    loop:
        Sleep(0.0)
        if (GetDataLayerEpoch() <> Start):
            break
    loop:
        Seen := GetDataLayerEpoch()
        Sleep(0.0)
        Sleep(0.0)
        if (GetDataLayerEpoch() = Seen):
            break

GetMaxDataLayerState<native><epic_internal>(Layers:[]subtype(data_layer))<reads>:data_layer_state
GetMinDataLayerState<native><epic_internal>(Layers:[]subtype(data_layer))<reads>:data_layer_state

# Runtime plumbing: the native side creates one instance per concrete layer class per world.
# Returns the instances not handed out yet, so the runtime component can start one watcher per instance.
TakeNewDataLayerInstances<native><epic_internal>()<transacts>:[]data_layer

# A Verse behavior reports the state it computed. Entity streaming then filters its cells by the layer states.
# Fails once the runtime is no longer active: the watcher then stops.
ReportDataLayerState<native><epic_internal>(Layer:data_layer, State:data_layer_state)<transacts><decides>:void

# Started by the native runtime (one hidden entity under the simulation entity).
# Runs one watcher per layer instance: report GetState(), then WaitForChange(), forever.
data_layer_runtime_component<native><epic_internal> := class<final_super>(component):
    OnSimulate<override>()<suspends>:void =
        loop:
            for (Layer : TakeNewDataLayerInstances()):
                spawn{ WatchDataLayer(Layer) }
            Sleep(0.0)

WatchDataLayer<epic_internal>(Layer:data_layer)<suspends>:void =
    loop:
        # Not written "if (not Report...): break": the effects of an expression under "not" are rolled back even when it
        # succeeds, which would undo the report.
        if (ReportDataLayerState[Layer, Layer.GetState()]):
            Layer.WaitForChange()
        else:
            break
