# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native}
using { /Verse.org/SpatialMath }
using { /Verse.org/Simulation }

@doc("3-dimensional box.")
@import_as("/*.FBoundedBox")
bounded_box<native><epic_internal> := struct<concrete><computes><predicts>:
    BoxMin<predicts><native>:vector3 = vector3{}
    BoxMax<predicts><native>:vector3 = vector3{}
    Valid<native>:logic = false

@doc("Implemented by classes whose instances can provide a bounds.")
bounded<native><epic_internal> := interface:

    @doc("Returns the associated bounded box for this object, in world space.")
    GetBoundedGlobalBox<epic_internal><native_callable>()<transacts>:bounded_box

    @doc("Returns the associated bounded box for this object, in local space.")
    GetBoundedLocalBox<epic_internal><native_callable>()<transacts>:bounded_box

@doc("Returns the bounds of this entity by accumulating bounded components, not including owned entities, in world space.")
(InEntity:entity).GetSelfGlobalBounds<native><epic_internal>()<transacts>:bounded_box

@doc("Returns the bounds of this entity by accumulating bounded components, including owned entities, in world space.")
(InEntity:entity).GetGlobalBounds<native><epic_internal>()<transacts>:bounded_box

@doc("Returns the bounds of this entity by accumulating bounded components, not including owned entities, in local space.")
(InEntity:entity).GetSelfLocalBounds<native><epic_internal>()<transacts>:bounded_box

@doc("Returns the bounds of this entity by accumulating bounded components, including owned entities, in local space.")
(InEntity:entity).GetLocalBounds<native><epic_internal>()<transacts>:bounded_box