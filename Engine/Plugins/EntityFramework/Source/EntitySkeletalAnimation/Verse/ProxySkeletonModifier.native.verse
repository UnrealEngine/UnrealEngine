# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

# Native base to support internal interfaces
@import_as("/Script/EntitySkeletalAnimation.UEntityProxySkeletonModifierBase")
proxy_skeleton_modifier_base<epic_internal><native> := class<epic_internal>{}

@doc("Follows the skeletal animation of another entity's animation source, so e.g. this mesh follows another mesh. SourceEntity's skeletal-animation stack output is republished as this stack's incoming skeleton.")
@experimental
@available{MinUploadedAtFNVersion := 4240}
proxy_skeleton_modifier<epic_internal><native> := class<epic_internal><final>(proxy_skeleton_modifier_base, modifier(skeleton)):

    Evaluate<native><override>(InValue:skeleton)<reads> : skeleton

    @doc("The entity whose skeletal animation to follow. While unset or unresolved, this mesh stays on its reference pose.")
    @editable
    @replicated("RepNotify")
    var SourceEntity<native><epic_internal>:?entity = false

    @doc("The retargeting method applied to the followed skeletal animation. Unset means plain remapping.")
    @editable
    var RetargetMethod<native><epic_internal>:?skeletal_animation_retarget_method = false

    OnRep_SourceEntity<private><native>():void

    # Internal construction function, used to register implementations
    NativeConstructInternal<private><native>()<transacts>:void

    block:
        NativeConstructInternal()
