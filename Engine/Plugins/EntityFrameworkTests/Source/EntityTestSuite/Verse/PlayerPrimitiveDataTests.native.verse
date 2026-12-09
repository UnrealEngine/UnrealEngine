# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

# Test types for the per-player custom primitive data loop: the server invalidates, the invalidation replicates,
# and every client computes its own value for the sibling mesh in Verse.

@experimental
@hide_in_editor
test_player_primitive_data_mesh_component<native><epic_internal> := class<final><epic_internal>(mesh_component):
    Mesh<override>:mesh = MakeAsset(mesh, "/Engine/BasicShapes/Cube.Cube")

# The color the server asks its clients to compute.
# The <predicts> fields are what the invalidation carries across;
# the compute callback reads them back off the context's user data.
@experimental
@hide_in_editor
@predicts_compatible
test_player_primitive_data_payload<native><epic_internal> := class<final><concrete><epic_internal>(player_primitive_data_payload):
    Red<epic_internal><native><predicts>:float = 0.0
    Green<epic_internal><native><predicts>:float = 0.0
    Blue<epic_internal><native><predicts>:float = 0.0

@experimental
@hide_in_editor
test_player_primitive_data_component<native><epic_internal> := class<final_super><epic_internal>(component):

    # Bumped by the compute callback below, so a test can tick until the dispatch actually happened
    # instead of guessing how many ticks the invalidation needs to cross the wire.
    # <predicts> rather than <transacts>: a predicts context accepts no weaker effect.
    OnComputed<epic_internal><native>()<predicts>:void

    # Native code cannot bind a Verse method to a Verse event,
    # and the predicts runtime registers the subscription against the world it is called from,
    # so both of these are driven from native code inside the server world's scope.
    SubscribeToComputeEvent<epic_internal><native_callable>():void =
        if (PrimitiveData := Entity.GetComponent[player_primitive_data_component]):
            PrimitiveData.ComputePlayerPrimitiveDataEvent.Subscribe(OnComputePlayerPrimitiveData)

    # One fresh payload per invalidation, the way a real consumer hands over its data.
    Invalidate<epic_internal><native_callable>(Red:float, Green:float, Blue:float):void =
        if (PrimitiveData := Entity.GetComponent[player_primitive_data_component]):
            PrimitiveData.InvalidatePlayerPrimitiveData(
                test_player_primitive_data_payload{Red := Red, Green := Green, Blue := Blue})

    # Client side, once per local player: writes the replicated color into the sibling mesh's custom primitive data store.
    # The engine flushes that store afterwards, which is what reaches the renderer.
    OnComputePlayerPrimitiveData<epic_internal>(Context:player_primitive_data_context)<predicts>:void =
        if (Payload := test_player_primitive_data_payload[Context.UserData]):
            Context.WriteVector4(0, Payload.Red, Payload.Green, Payload.Blue, 1.0)
            OnComputed()
