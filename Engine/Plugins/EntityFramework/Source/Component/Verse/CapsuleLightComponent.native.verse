# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Colors }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("A `capsule_light_component` emits light in all directions into the scene from a capsule shaped source with a specified radius and length. A radius and length of 0 makes it a point light. You can use these\n{
     }to simulate any kind of light sources that emit in all directions and need an elongated source shape, such as a long light bulb.")
capsule_light_component<native><public> := class<final>(light_component, bounded):

    @doc("Set the visible light intensity emitted in SI unit Candela.\n{
         }Specified before ColorFilter (which multiplies each color component after the intensity calculation and can change the effective intensity of the light).")
    var Intensity<public><getter(GetIntensity)><setter(SetIntensity)>:float = external{}

    @doc("The bounds of the light's visible influence. This clamping of the light's influence is not physically correct but very important for performance,\n{
         }larger lights cost more. The light falloff is based on Inverse Square law. Towards the tail end of the AttenuationRadius,\n{
         }there is an additional smoothing factor to fade out the light contribution to 0 to avoid a hard cutoff.")
    var AttenuationRadius<public><getter(GetAttenuationRadius)><setter(SetAttenuationRadius)>:?float = external{}

    @doc("Radius of the source capsule shape in centimeters around the local Z axis. Note that light shapes which intersect shadow casting geometry can cause shadowing artifacts.")
    var SourceRadius<public><getter(GetSourceRadius)><setter(SetSourceRadius)>:float = external{}

    @doc("Length of the source capsule shape in centimeters along the local Z axis. Note that light shapes which intersect shadow casting geometry can cause shadowing artifacts.")
    var SourceLength<public><getter(GetSourceLength)><setter(SetSourceLength)>:float = external{}


    # Intensity Internals

    GetIntensity<private><native>(:accessor)<transacts>:float
    SetIntensity<private><native>(:accessor, InIntensity:float)<transacts>:void

    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("Set the visible light intensity emitted in SI unit Candela.")
    @display_name("Intensity")
    @replicated("RepNotify")
    var _Intensity<private><native>:float = 8.0

    OnRep__Intensity<native>():void


    # Attenuation Radius Internals

    GetAttenuationRadius<private><native>(:accessor)<transacts>:?float
    SetAttenuationRadius<private><native>(:accessor, InAttenuationRadius:?float)<transacts>:void

    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("The bounds of the light's visible influence, in centimeters.")
    @display_name("AttenuationRadius")
    @replicated("RepNotify")
    var _AttenuationRadius<private><native>:?float = option{1000.0}

    OnRep__AttenuationRadius<native>():void


    # Source Radius Internals

    GetSourceRadius<private><native>(:accessor)<transacts>:float
    SetSourceRadius<private><native>(:accessor, InSourceRadius:float)<transacts>:void

    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("Radius of the source capsule shape in centimeters around the local Z axis.")
    @display_name("SourceRadius")
    @replicated("RepNotify")
    var _SourceRadius<private><native>:float = 10.0

    OnRep__SourceRadius<native>():void


    # Source Length Internals

    GetSourceLength<private><native>(:accessor)<transacts>:float
    SetSourceLength<private><native>(:accessor, InSourceLength:float)<transacts>:void

    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("Length of the source capsule shape in centimeters along the local Z axis.")
    @display_name("SourceLength")
    @replicated("RepNotify")
    var _SourceLength<private><native>:float = 50.0

    OnRep__SourceLength<native>():void

    # bounded interface
    @doc("Returns the bounded box of this component, in world space.")
    GetBoundedGlobalBox<override><native>()<reads>:bounded_box

    @doc("Returns the bounded box of this component, in local space.")
    GetBoundedLocalBox<override><native>()<reads>:bounded_box

    ###########################################################################
    # FN1 Internal Extensions BEGIN

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Whether to use physically based inverse squared distance falloff")
    @category("Epic Internal")
    UseInverseSquaredFalloff<native><epic_internal>:logic = true

    @editable_slider(float):
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
        MinValue := option{ 2.0 }
        MaxValue := option{ 16.0 }
    @doc("Controls the radial falloff of the light when UseInverseSquaredFalloff is disabled")
    @category("Epic Internal")
    LightFalloffExponent<native><epic_internal>:float = 8.0

    # FN1 Internal Extensions END
    ###########################################################################
