# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Colors }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("A `rect_light_component` emits light into the scene from a rectangular plane with a specified width and height. You can use these\n{
     }to simulate any kind of light sources that have rectangular areas, such as televisions or monitor screens, overhead lighting\n{
     }fixtures, or wall sconces.")
rect_light_component<native><public> := class<final>(light_component, bounded):

    @doc("Set the visible light intensity emitted in SI unit Candela.\n{
         }Specified before ColorFilter (which multiplies each color component after the intensity calculation and can change the effective intensity of the light).")
    var Intensity<public><getter(GetIntensity)><setter(SetIntensity)>:float = external{}

    @doc("The bounds of the light's visible influence, in centimeters. This clamping of the light's influence is not physically correct but very important for performance,\n{
         }larger lights cost more. The light falloff is based on Inverse Square law. Towards the tail end of the AttenuationRadius,\n{
         }there is an additional smoothing factor to fade out the light contribution to 0 to avoid a hard cutoff.")
    var AttenuationRadius<public><getter(GetAttenuationRadius)><setter(SetAttenuationRadius)>:?float = external{}

    @doc("The width of the light source rect, in centimeters. Note that light source shapes which intersect shadow casting geometry can cause shadowing artifacts.")
    var SourceWidth<public><getter(GetSourceWidth)><setter(SetSourceWidth)>:float = external{}

    @doc("The height of the light source rect, in centimeters. Note that light source's shapes which intersect shadow casting geometry can cause shadowing artifacts.")
    var SourceHeight<public><getter(GetSourceHeight)><setter(SetSourceHeight)>:float = external{}

    @doc("The angle of the barn door in degrees attached to the light source rect. Clamped between 0.0 and 90.0 degrees.")
    var BarnDoorAngleDegrees<public><getter(GetBarnDoorAngleDegrees)><setter(SetBarnDoorAngleDegrees)>:float = external{}
   
    @doc("The length of the barn door attached to the light source rect, in centimeters.")
    var BarnDoorLength<public><getter(GetBarnDoorLength)><setter(SetBarnDoorLength)>:float = external{}

    #@doc("Texture mapped to the light source rectangle.")
    #var SourceTexture<public><getter(GetSourceTexture)><setter(SetSourceTexture)>:?texture = external{}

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


    # Source Width Internals

    GetSourceWidth<private><native>(:accessor)<transacts>:float
    SetSourceWidth<private><native>(:accessor, InSourceWidth:float)<transacts>:void

    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("The width of the light source rect, in centimeters.")
    @display_name("SourceWidth")
    @replicated("RepNotify")
    var _SourceWidth<private><native>:float = 64.0

    OnRep__SourceWidth<native>():void

    # bounded interface
    @doc("Returns the bounded box of this component, in world space.")
    GetBoundedGlobalBox<override><native>()<reads>:bounded_box

    @doc("Returns the bounded box of this component, in local space.")
    GetBoundedLocalBox<override><native>()<reads>:bounded_box

    # Source Height Internals

    GetSourceHeight<private><native>(:accessor)<transacts>:float
    SetSourceHeight<private><native>(:accessor, InSourceHeight:float)<transacts>:void

    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("The height of the light source rect, in centimeters.")
    @display_name("SourceHeight")
    @replicated("RepNotify")
    var _SourceHeight<private><native>:float = 64.0

    OnRep__SourceHeight<native>():void


    # Barn Door Angle Degrees Internals
 
    GetBarnDoorAngleDegrees<private><native>(:accessor)<transacts>:float
    SetBarnDoorAngleDegrees<private><native>(:accessor, InBarnDoorAngleDegrees:float)<transacts>:void

    @editable_slider(float):
        EditorIgnoreAccessSpecifiers := true
        MinValue := option{ 0.0 }
        MaxValue := option{ 90.0 }
    @tool_tip("The angle of the barn door in degrees attached to the light source rect.")
    @display_name("BarnDoorAngleDegrees")
    @replicated("RepNotify")
    var _BarnDoorAngleDegrees<private><native>:float = 88.0

    OnRep__BarnDoorAngleDegrees<native>():void


    # Barn Door Length Internals

    GetBarnDoorLength<private><native>(:accessor)<transacts>:float
    SetBarnDoorLength<private><native>(:accessor, InBarnDoorLength:float)<transacts>:void

    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("The length of the barn door attached to the light source rect, in centimeters.")
    @display_name("BarnDoorLength")
    @replicated("RepNotify")
    var _BarnDoorLength<private><native>:float = 20.0

    OnRep__BarnDoorLength<native>():void

    # Source Texture

    #GetSourceTexture<private><native>(:accessor)<transacts>:?texture
    #SetSourceTexture<private><native>(:accessor, InSourceTexture:?texture)<transacts>:void

    #@editable_non_concrete
    #@display_name("SourceTexture")
    #@replicated("RepNotify")
    #var _SourceTexture<private><native>:?texture = false

    #OnRep__SourceTexture<native>():void