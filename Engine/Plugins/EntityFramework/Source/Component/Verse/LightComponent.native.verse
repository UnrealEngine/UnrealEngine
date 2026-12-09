# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Colors }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Base class for light components in the SceneGraph.\n{
     }\n{
     }Dependencies:\n{
     }  * `transform_component` on the entity positions the light.\n{
     }\n{
     }Examples of components implementing `light_component`:\n{
     }  * `directional_light_component`\n{
     }  * `capsule_light_component`\n{
     }  * `sphere_light_component`\n{
     }  * `rect_light_component`\n{
     }  * `spot_light_component`")
light_component<native><public> := class<abstract><epic_internal><final_super>(component, enableable):

    # component interface
    OnInitializedInternal<native><override>():void
    OnUninitializingInternal<native><override>():void
    OnAddedToSceneInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void

    # Public Properties

    @doc("Whether the light should cast any shadows.")
    var CastShadows<public><getter(GetCastShadows)><setter(SetCastShadows)>:logic = external{}

    @doc("Set the filter color of the light. This acts as a colored filter in front of the light source. Note that this can change the light's effective intensity. In normalized range 0-1.")
    var ColorFilter<public><getter(GetColorFilter)><setter(SetColorFilter)>:color = external{}

    @doc("Multiplier on specular highlights. Can be used to artistically remove highlights mimicking polarizing filters or photo touch up. Any value besides 1.0 is not physical. 0.0 means no specular contribution from this light.")
    var SpecularScale<public><getter(GetSpecularScale)><setter(SetSpecularScale)>:float = external{}

    @doc("Multiplier on diffuse lighting. Any value besides 1.0 is not physical. 0.0 means no diffuse contribution from this light.")
    var DiffuseScale<public><getter(GetDiffuseScale)><setter(SetDiffuseScale)>:float = external{}

    # Implements enableable interface

    @doc("Enables rendering of this light.")
    Enable<native><override>():void

    @doc("Disables rendering of this light.")
    Disable<native><override>():void

    @doc("Succeeds if the component is enabled, fails if it's disabled.")
    IsEnabled<native><override>()<decides><transacts>:void

    # enableable internals

    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("Whether or not the light should render.")
    @display_priority("1")
    @replicated("RepNotify")
    var Enabled<private><native>:logic = true 

    OnRep_Enabled<private><native>():void

    # Cast Shadows Internals

    GetCastShadows<private><native>(:accessor)<transacts>:logic
    SetCastShadows<private><native>(:accessor, InCastShadows:logic)<transacts>:void

    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("Whether the light should cast any shadows.")
    @display_priority("2")
    @display_name("CastShadows")
    @replicated("RepNotify")
    var _CastShadows<private><native>:logic = true

    OnRep__CastShadows<native>():void

    # ColorFilter Internals

    GetColorFilter<private><native>(:accessor)<transacts>:color
    SetColorFilter<private><native>(:accessor, InColorFilter:color)<transacts>:void

    GetColorFilter<private>(:accessor, MemberName:[]char)<transacts>:float = 
        case(MemberName):
            "R" => return _ColorFilter.R
            "G" => return _ColorFilter.G
            "B" => return _ColorFilter.B
            _ => return 0.0

    SetColorFilter<private>(:accessor, MemberName:[]char, MemberValue:float)<transacts>:void = 
        var NewColor:color = _ColorFilter;
        case(MemberName):
            "R" => set NewColor.R = MemberValue
            "G" => set NewColor.G = MemberValue
            "B" => set NewColor.B = MemberValue
            _ =>
        set ColorFilter = NewColor

    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("Set the filter color of the light. This acts as a colored filter in front of the light source.")
    @display_priority("3")
    @display_name("ColorFilter")
    @replicated("RepNotify")
    var _ColorFilter<private><native>:color = NamedColors.White

    OnRep__ColorFilter<native>():void

    # SpecularScale Internals

    GetSpecularScale<private><native>(:accessor)<transacts>:float
    SetSpecularScale<private><native>(:accessor, InSpecularScale:float)<transacts>:void

    @editable_slider(float):
        EditorIgnoreAccessSpecifiers := true
        MinValue := option{ 0.0 }
        MaxValue := option{ 1.0 }
    @tool_tip("Multiplier on specular highlights. Can be used to artistically remove highlights mimicking polarizing filters or photo touch up. Any value besides 1.0 is not physical.")
    @display_priority("4")
    @display_name("SpecularScale")
    @replicated("RepNotify")
    var _SpecularScale<private><native>:float = 1.0

    OnRep__SpecularScale<native>():void

    # DiffuseScale Internals

    GetDiffuseScale<private><native>(:accessor)<transacts>:float
    SetDiffuseScale<private><native>(:accessor, InDiffuseScale:float)<transacts>:void

    @editable_slider(float):
        EditorIgnoreAccessSpecifiers := true
        MinValue := option{ 0.0 }
        MaxValue := option{ 1.0 }
    @tool_tip("Multiplier on diffuse lighting. Any value besides 1.0 is not physical.")
    @display_priority("5")
    @display_name("DiffuseScale")
    @replicated("RepNotify")
    var _DiffuseScale<private><native>:float = 1.0

    OnRep__DiffuseScale<native>():void

    ###########################################################################
    # FN1 Internal Extensions BEGIN

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Whether to enable lighting on the default channel for all primitives and lights")
    @category("Epic Internal")
    EnableLightingChannel0<native><epic_internal>:logic = true

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Whether to enable lighting on the first custom channel")
    @category("Epic Internal")
    EnableLightingChannel1<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Whether to enable lighting on the second custom channel")
    @category("Epic Internal")
    EnableLightingChannel2<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Whether the light affects global illumination, when ray-traced global illumination is enabled")
    @category("Epic Internal")
    AffectGlobalIllumination<native><epic_internal>:logic = true

    @editable_slider(float):
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
        MinValue := option{0.0}
        MaxValue := option{6.0}
    @doc("Scales the indirect lighting contribution from this light")
    @category("Epic Internal")
    IndirectLightingIntensity<native><epic_internal>:float = 1.0

    @editable_slider(float):
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
        MinValue := option{0.0}
        MaxValue := option{4.0}
    @doc("Intensity of the volumetric scattering from this light")
    @category("Epic Internal")
    VolumetricScatteringIntensity<native><epic_internal>:float = 1.0

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Whether the light shadows volumetric fog")
    @category("Epic Internal")
    CastVolumetricShadow<native><epic_internal>:logic = false

    ####
    # Light Shaft settings
    ####

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Whether to render light shaft bloom from this light")
    @category("Epic Internal")
    EnableLightShaftBloom<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Scales the additive color")
    @category("Epic Internal")
    BloomScale<native><epic_internal>:float = 0.2

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Scene color must be larger than this to create bloom in the light shafts")
    @category("Epic Internal")
    BloomThreshold<native><epic_internal>:float = 0.0

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("After exposure is applied, scene color brightness larger than the max brightness will be rescaled down to the max brightness")
    @category("Epic Internal")
    BloomMaxBrightness<native><epic_internal>:float = 100.0

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Multiplies against scene color to create the bloom color")
    @category("Epic Internal")
    BloomTint<native><epic_internal>:color = NamedColors.White

    ####
    # Light Function settings
    ####

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("The light function material to be applied to this light")
    @category("Epic Internal")
    LightFunctionMaterial<native><epic_internal>:?material = false

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Scales the light function projection. X and Y scale in the directions perpendicular to the light's direction, Z scales along the light direction.")
    @category("Epic Internal")
    LightFunctionScale<native><epic_internal>:vector3 = vector3 { Forward:=1024.0, Left:=1024.0, Up:=1024.0 }

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("Distance, in centimeters, at which the light function should be completely faded to the configured disabled brightness")
    @category("Epic Internal")
    LightFunctionFadeDistance<native><epic_internal>:float = 100000.0

    @editable_slider(float):
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
        MinValue := option{0.0}
        MaxValue := option{1.0}
    @doc("Brightness factor applied to the light when the light function is specified but disabled")
    @category("Epic Internal")
    LightFunctionDisabledBrightness<native><epic_internal>:float = 0.5

    ####
    # Light Profile settings
    ####

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @display_name("IES Profile Texture")
    @doc("If true, take light brightness from IES profile texture. If false, use the light brightness. The maximum light in one direction is used to define no masking. Will be disabled if a valid IES profile texture is not supplied.")
    @category("Epic Internal")
    IESProfileTexture<native><epic_internal>:?texture = false

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @display_name("Use IES Intensity")
    @doc("If true, take light brightness from IES profile texture. If false, use the light brightness. The maximum light in one direction is used to define no masking. Will be disabled if a valid IES profile texture is not supplied.")
    @category("Epic Internal")
    UseIESIntensity<native><epic_internal>:logic = false

    @editable_slider(float):
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
        MinValue := option{0.0}
        MaxValue := option{10.0}
    @display_name("IES Intensity Scale")
    @doc("Global scale for IES brightness contribution. Only available when \"Use IES Intensity\" is selected, and a valid IES profile texture is set.")
    @category("Epic Internal")
    IESIntensityScale<native><epic_internal>:float = 1.0

    ####
    # Color Temperature settings
    ####

    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @doc("If true, tint the light by the color of a black body at the temperature set in Temperature. If false, the light uses a white (D65) illuminant.")
    @category("Epic Internal")
    UseTemperature<native><epic_internal>:logic = false

    @editable_slider(float):
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
        MinValue := option{1700.0}
        MaxValue := option{12000.0}
    @doc("Color temperature of the light in Kelvin. Only applied when UseTemperature is enabled.")
    @category("Epic Internal")
    Temperature<native><epic_internal>:float = 6500.0

    # FN1 Internal Extensions END
    ###########################################################################
