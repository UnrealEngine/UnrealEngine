# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("A owner of a modifier of skeletons, used to animate meshes using skeletal animation")
@experimental
@available{MinUploadedAtFNVersion := 4100}
has_skeletal_animation<epic_internal><native> := interface<epic_internal>:
    # TODO: This should be owned(modifier_stack(skeleton))
    @editable{EditorIgnoreAccessSpecifiers := true}
    @category("Animation")
    SkeletalAnimation<epic_internal>:modifier_stack(skeleton)

    GetSkeletalAnimation<epic_internal><native_callable>():modifier_stack(skeleton) = SkeletalAnimation
