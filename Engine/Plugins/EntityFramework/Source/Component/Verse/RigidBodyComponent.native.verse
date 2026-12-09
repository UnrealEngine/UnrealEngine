# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

DynamicBodyToolTip<localizes>:message = "Enable/disable simulation of this body."
MassToolTip<localizes>:message = "The mass to use for component."
GravityGroupIndexToolTip<localizes>:message = "The gravity group index to use for component."
MaxAngularVelocityToolTip<localizes>:message = "The max angular velocity to use for component."

# WARNING: rigid_body_component will disappear eventually, as it's an unapproved design. For approved design, see: mesh_part, has_dynamic, has_collision
@hide_in_editor
@experimental
rigid_body_component<epic_internal><native> := class<final><epic_internal><final_super>(component):

    # component interface
    OnInitializedInternal<native><override>():void
    OnUninitializingInternal<native><override>():void
    OnAddedToSceneInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void
    OnBeginSimulationInternal<native><override>():void
    OnEndSimulationInternal<native><override>():void

    @doc("Enable/Disable simulation of this body.")
    @experimental
    var Dynamic<public><getter(GetDynamic)><setter(SetDynamic)>:logic = external{}

    @doc("The mass to use for component.")
    @experimental
    @editable
    var MassInKg<public><getter(GetMassInKg)><setter(SetMassInKg)>:float = external{}

    @doc("The gravity group index to use for component.")
    @experimental
    @editable
    var GravityGroupIndex<public><getter(GetGravityGroupIndex)><setter(SetGravityGroupIndex)>:int = external{}

    @doc("The max angular velocity to use for component.")
    @experimental
    @editable
    var MaxAngularVelocityInRadians<public><getter(GetMaxAngularVelocityInRadians)><setter(SetMaxAngularVelocityInRadians)>:float = external{}

    # Begin Dynamic implementation
    @experimental
    @editable:
        EditorIgnoreAccessSpecifiers := true
        ToolTip := DynamicBodyToolTip
    @display_name("Dynamic")
    @replicated("RepNotify")
    var DynamicInternal<private><native>:logic = false
    GetDynamic<private>(:accessor)<transacts>:logic = DynamicInternal
    SetDynamic<private><native>(:accessor, NewDynamic:logic)<transacts>:void
    OnRep_DynamicInternal<private><native>()<transacts>:void
    # End Dynamic implementation

    # Begin Mass implementation
    @experimental
    @editable:
        EditorIgnoreAccessSpecifiers := true
        ToolTip := MassToolTip
    @display_name("Mass")
    @replicated("RepNotify")
    var MassInKgInternal<private><native>:float = 983.039978
    GetMassInKg<private>(Accessor:accessor)<transacts>:float = MassInKgInternal
    SetMassInKg<private><native>(Accessor:accessor, NewValue:float)<transacts>:void
    OnRep_MassInKgInternal<private><native>()<transacts>:void
    # End Mass implementation

    # Begin GravityGroupIndex implementation
    @experimental
    @editable:
        EditorIgnoreAccessSpecifiers := true
        ToolTip := GravityGroupIndexToolTip
    @display_name("GravityGroupIndex")
    @replicated("RepNotify")
    var GravityGroupIndexInternal<private><native>:int = 2
    GetGravityGroupIndex<private>(Accessor:accessor)<transacts>:int = GravityGroupIndexInternal
    SetGravityGroupIndex<private><native>(Accessor:accessor, NewValue:int)<transacts>:void
    OnRep_GravityGroupIndexInternal<private><native>()<transacts>:void
    # End GravityGroupIndex implementation

    # Begin Max Angular Velocity implementation
    @experimental
    @editable:
        EditorIgnoreAccessSpecifiers := true
        ToolTip := MaxAngularVelocityToolTip
    @display_name("MaxAngularVelocity")
    @replicated("RepNotify")
    var MaxAngularVelocityInRadiansInternal<private><native>:float = 6.0
    GetMaxAngularVelocityInRadians<private>(Accessor:accessor)<transacts>:float = MaxAngularVelocityInRadiansInternal
    SetMaxAngularVelocityInRadians<private><native>(Accessor:accessor, NewValue:float)<transacts>:void
    OnRep_MaxAngularVelocityInRadiansInternal<private><native>()<transacts>:void
    # End Max Angular Velocity implementation
