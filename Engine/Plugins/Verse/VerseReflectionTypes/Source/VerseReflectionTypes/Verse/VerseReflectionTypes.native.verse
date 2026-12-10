# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using {/Verse.org/Native }

# Verse-side types for UE intrinsics that Verse has no direct representation for. Each is a refinement of the Verse type
# the BPVM converts to and from at a reflected call boundary, so a literal outside the UE range is a compile error and a
# computed value must be narrowed with a failable cast, e.g. `if (Narrow := ue_reflection.int32_t[Wide]) { ... }`.
# These are boundary types only: a UE *field* of one of these types still has a different memory layout from the Verse
# storage, so fields are not declared through them.
ue_reflection<public> := module{

    byte_t<public> := type{X : int where X >= 0, X <= 255 }
    int8_t<public> := type{X : int where X >= -128, X <= 127 }
    int32_t<public> := type{X : int where X >= -2147483648, X <= 2147483647 }
    float32_t<public> := type{X : float where X >= -3.4028234663852886e+38, X <= 3.4028234663852886e+38 }

}

# BPVerse-only RPC markers. Applying one of these to a method of a BPVerse actor or actor component class makes it a UE
# remote procedure call; the native handler in the VerseReflectionTypes module applies the UFunction flags. There is one
# attribute per valid direction/reliability combination so the compiler itself enforces validity: exactly one of them
# may be applied to a function, e.g. `@rpc_server_reliable` on the line above the method.
@attribscope_function @customattribhandler
rpc_server_reliable<public> := class<internal><computes>(attribute) {}
@attribscope_function @customattribhandler
rpc_server_unreliable<public> := class<internal><computes>(attribute) {}
@attribscope_function @customattribhandler
rpc_client_reliable<public> := class<internal><computes>(attribute) {}
@attribscope_function @customattribhandler
rpc_client_unreliable<public> := class<internal><computes>(attribute) {}
@attribscope_function @customattribhandler
rpc_multicast_reliable<public> := class<internal><computes>(attribute) {}
@attribscope_function @customattribhandler
rpc_multicast_unreliable<public> := class<internal><computes>(attribute) {}
