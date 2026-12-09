# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@experimental
@hide_in_editor
@available{MinUploadedAtFNVersion := 4200}
test_skeletal_mesh_component<native><epic_internal> := class<final><epic_internal>(mesh_component, has_skeletal_animation):
    Mesh<override>:mesh = MakeAsset(mesh, "/Engine/EngineMeshes/SkeletalCube.SkeletalCube")

    SkeletalAnimation<override>:modifier_stack(skeleton) = MakeSkeletonModifierStack()

@experimental
@hide_in_editor
@available{MinUploadedAtFNVersion := 4200}
test_skeletal_animation<native><epic_internal> := class<concrete><epic_internal>(skeletal_animation):
    InternalAsset<override>:animation_asset = MakeAsset(animation_sequence, "/EntityFrameworkTests/AnimationTest/TestAnimation.TestAnimation")

    AutoPlay<override>:logic = false

    @replicated("")
    IsLooping<epic_internal><native>:logic = false

    EndTime<override><native><final>:float = 1.0

    GetDuration<override>()<reads><decides>:float = 
        not IsLooping?
        EndTime

    GetIsLooping<override>()<reads>:logic = IsLooping

@experimental
@hide_in_editor
@available{MinUploadedAtFNVersion := 4200}
test_skeletal_animation_looping<native><epic_internal> := class<final><concrete><epic_internal>(test_skeletal_animation):
    IsLooping<override>:logic = true

# Plays a uaf_system. Tests author it in memory at this path first.
@experimental
@hide_in_editor
@available{MinUploadedAtFNVersion := 4200}
test_uaf_system_animation<native><epic_internal> := class<final><concrete><epic_internal>(skeletal_animation):
    InternalAsset<override>:animation_asset = MakeAsset(uaf_system, "/Temp/UAFMeshTransformTestSystem.UAFMeshTransformTestSystem")

# A test-only sink used to verify that a listenable event fires. Its native OnSignal increments a C++-side
# counter; SubscribeTo binds OnSignal to the supplied event so native test code can subscribe to any
# listenable (Play/Pause/Stop/PreFinish/easing events) and assert the signal count.
@experimental
@hide_in_editor
@available{MinUploadedAtFNVersion := 4200}
skeletal_animation_test_event_sink<native><epic_internal> := class<final><concrete><epic_internal>():
    # C++ body increments the native counter. <transacts> matches the callback effect a plain listenable
    # expects (see Stop/Cancel subscribed to PostEaseOutEvent in SkeletalAnimationPlay.native.verse).
    OnSignal<epic_internal><native>()<transacts>:void

    # Native-callable bridge: binding a native method to an event must go through Verse.
    SubscribeTo<epic_internal><native_callable>(Event:listenable())<transacts>:void = Event.Subscribe(OnSignal)
