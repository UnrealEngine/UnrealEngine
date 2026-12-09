# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Colors }
using { /Verse.org/Native }
using { /Verse.org/SpatialMath }
using { /Verse.org/Simulation }
using { /Verse.org/SceneGraph }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Define a region in space over which rendering settings are modified")
render_settings_volume_component<native><epic_internal> := class<epic_internal><final_super>(component, enableable):

    # Implement component interface
    OnInitializedInternal<native><override>():void
    OnUninitializingInternal<native><override>():void
    OnAddedToSceneInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void

    # Implement enableable interface
    Enable<native><override>():void
    Disable<native><override>():void
    IsEnabled<native><override>()<decides><transacts>:void
	@editable{EditorIgnoreAccessSpecifiers := true}
	@display_name("Is Enabled")
	var _IsEnabled<private><native>:logic = true
    
    # Priority
    @doc("In the case of overlapping volumes the one with the highest priority overrides the lower priority ones. The order is undefined if two or more overlapping volumes have the same priority.")
    @category("Epic Internal")
    @display_name("Priority")
    var Priority<epic_internal><getter(GetPriority)><setter(SetPriority)>:rational = external{}
    GetPriority<private><native>(:accessor)<transacts>:rational
    SetPriority<private><native>(:accessor, InValue:rational)<transacts>:void
    @editable:
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
    @tool_tip("In the case of overlapping volumes the one with the highest priority overrides the lower priority ones. The order is undefined if two or more overlapping volumes have the same priority.")
    @category("Epic Internal")
    @display_name("Priority")
    @replicated("RepNotify")
    var _Priority<private><native>:rational = 0
    OnRep__Priority<native>():void

    # BlendRadius
    @doc("World space radius around the volume that is used for blending. If the volume is not bounded (global), this parameter has no effect.")
    @category("Epic Internal")
    @display_name("Blend Radius")
    var BlendRadius<epic_internal><getter(GetBlendRadius)><setter(SetBlendRadius)>:float = external{}
    GetBlendRadius<private><native>(:accessor)<transacts>:float
    SetBlendRadius<private><native>(:accessor, InValue:float)<transacts>:void
    @editable_slider(float):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        MinValue := option{0.0}
    @tool_tip("World space radius around the volume that is used for blending. If the volume is not bounded (global), this parameter has no effect.")
    @category("Epic Internal")
    @display_name("Blend Radius")
    @replicated("RepNotify")
    var _BlendRadius<private><native>:float = 0.0
    OnRep__BlendRadius<native>():void

    # BlendWeight
    @doc("Reduce the effect of this volume by reducing the blend weight. At 0.5, each setting is linearly blended halfway between its old value and the value specified by this volume.\n{
        }At 0, this volume has no effect. At 1, this volume is at full intensity.")
    @category("Epic Internal")
    @display_name("Blend Weight")
    var BlendWeight<epic_internal><getter(GetBlendWeight)><setter(SetBlendWeight)>:float = external{}
    GetBlendWeight<private><native>(:accessor)<transacts>:float
    SetBlendWeight<private><native>(:accessor, InValue:float)<transacts>:void
    @editable_slider(float):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        MinValue := option{0.0}
        MaxValue := option{1.0}
    @tool_tip("Reduce the effect of this volume by reducing the blend weight. At 0.5, each setting is linearly blended halfway between its old value and the value specified by this volume.\n{
            }At 0, this volume has no effect. At 1, this volume is at full intensity.")
    @category("Epic Internal")
    @display_name("Blend Weight")
    @replicated("RepNotify")
    var _BlendWeight<private><native>:float = 1.0
    OnRep__BlendWeight<native>():void
