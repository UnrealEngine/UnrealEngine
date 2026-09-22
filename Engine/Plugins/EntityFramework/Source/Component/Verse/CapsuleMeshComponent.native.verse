# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Procedural capsule geometry.")
@experimental
capsule_mesh_component<native><epic_internal> := class<final_super><epic_internal>(mesh_component):

    OnInitializedInternal<native><override>():void

    @doc("Radius of the capsule in centimeters.")
    var Radius<epic_internal><getter(GetRadius)><setter(SetRadius)>:float = external{}
    GetRadius<private><native>(:accessor)<transacts>:float
    SetRadius<private><native>(:accessor, InRadius:float)<transacts>:void

    @doc("Length of the cylindrical mid-section in centimeters.")
    var Height<epic_internal><getter(GetHeight)><setter(SetHeight)>:float = external{}
    GetHeight<private><native>(:accessor)<transacts>:float
    SetHeight<private><native>(:accessor, InHeight:float)<transacts>:void

    @doc("Sets `Radius` and `Height` together.")
    SetSize<epic_internal><native>(InRadius:float, InHeight:float)<transacts>:void

    # Radius internals
    @editable
    @tool_tip("Radius of the capsule in centimeters, measured around the local Z axis.")
    @display_name("Radius")
    @replicated("RepNotify")
    var _Radius<private><native>:float = 34.0
    OnRep__Radius<private><native>():void

    # Height internals
    @editable
    @tool_tip("Length of the cylindrical section in centimeters, excluding the hemispherical caps.")
    @display_name("Height")
    @replicated("RepNotify")
    var _Height<private><native>:float = 100.0
    OnRep__Height<private><native>():void
