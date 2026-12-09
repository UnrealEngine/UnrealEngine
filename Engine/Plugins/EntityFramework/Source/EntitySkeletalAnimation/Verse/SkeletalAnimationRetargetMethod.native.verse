# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Simulation }

# Native base to support internal interfaces
@import_as("/Script/EntitySkeletalAnimation.USkeletalAnimationRetargetMethodBase")
skeletal_animation_retarget_method_base<epic_internal><native> := class<epic_internal>{}

@doc("A method used to retarget skeletal animation between different skeletons. Unset on a proxy_skeleton_modifier means plain remapping.")
@experimental
skeletal_animation_retarget_method<epic_internal><native> := class<epic_internal><abstract>(skeletal_animation_retarget_method_base){}

@doc("Retargets bone translations using the per-bone retarget modes authored on the target skeleton.")
@display_name("Translation Retarget")
@experimental
translation_retarget_method<epic_internal><native> := class<epic_internal><final>(skeletal_animation_retarget_method){}
