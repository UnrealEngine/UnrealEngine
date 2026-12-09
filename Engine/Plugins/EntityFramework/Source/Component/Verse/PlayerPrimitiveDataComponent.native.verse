# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Computes per-client Custom Primitive Data for the sibling mesh_component, letting each client render a different value for a CPD-bound material parameter.")
player_primitive_data_component<epic_internal><native> := class<final_super>(component):

    @doc("Triggers ComputePlayerPrimitiveDataEvent on each client, once per local player, passing UserData to the callbacks.")
    InvalidatePlayerPrimitiveData<epic_internal>(UserData:player_primitive_data_payload):void =
        # The invalidation works by subscribing a dummy function on UserData to PlayerPrimitiveDataTransportEvent,
        # effectively replicating the UserData object to the client and triggering a client side C++ delegate,
        # signalling the client to invoke the callbacks registered to ComputePlayerPrimitiveDataEvent.
        if (PrevSub := PrevTransportEventSubscription?):
            PrevSub.Cancel()
        set PrevTransportEventSubscription = option{UserData.SubscribeToEvent(PlayerPrimitiveDataTransportEvent)}

    @transient
    @doc("Subscribe to set the sibling mesh's custom primitive data per local player. The server triggers it with InvalidatePlayerPrimitiveData.")
    ComputePlayerPrimitiveDataEvent<epic_internal><native><predicts>:listenable(player_primitive_data_context) = subscribable_event_intrnl(player_primitive_data_context){}

    # The payload subscribes to this on the server, triggering a client side C++ delegate (OnPredictsFuncRegistered) which dispatches ComputePlayerPrimitiveDataEvent per local player.
    @transient
    PlayerPrimitiveDataTransportEvent<private><native><predicts>:subscribable_event_intrnl() = subscribable_event_intrnl(){}
    var PrevTransportEventSubscription<private>:?cancelable = false
