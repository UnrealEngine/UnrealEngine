# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Colors }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("A `directional_light_component` simulates light that is being emitted from a source that is infinitely {
     }far away. This means that all shadows cast by this light will be parallel, making this the ideal choice {
     }for simulating sunlight.")
directional_light_component<native><public> := class<final>(light_component):

    # component interface
    OnAddedToSceneInternal<native><override>():void

    @doc("Intensity of the light hitting the surface. In Lux (Lumen per square meter).")
    var Illuminance<public><getter(GetIlluminance)><setter(SetIlluminance)>:float = external{}

    @doc("Angle subtended by light source in degrees (also known as angular diameter). Defaults to 0.5357 which is the angle for our sun.")
    var SourceAngleDegrees<public><getter(GetSourceAngleDegrees)><setter(SetSourceAngleDegrees)>:float = external{}

    # Illuminance Internals

    GetIlluminance<private><native>(:accessor)<transacts>:float
    SetIlluminance<private><native>(:accessor, InIlluminance:float)<transacts>:void

    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("Intensity of the light hitting the surface. In Lux (Lumen per square meter).")
    @display_name("Illuminance")
    @replicated("RepNotify")
    var _Illuminance<private><native>:float = 10.0

    OnRep__Illuminance<native>():void

    # SourceAngleDegrees Internals

    GetSourceAngleDegrees<private><native>(:accessor)<transacts>:float
    SetSourceAngleDegrees<private><native>(:accessor, InSourceAngleDegrees:float)<transacts>:void

    @editable{EditorIgnoreAccessSpecifiers := true}
    @ui_min("0.0")
    @ui_max("5.0")
    @tool_tip("Angle subtended by light source in degrees (also known as angular diameter).")
    @display_name("Source Angle Degrees")
    @replicated("RepNotify")
    var _SourceAngleDegrees<private><native>:float = 0.5357

    OnRep__SourceAngleDegrees<native>():void

    ###########################################################################
    # FN1 Internal Extensions BEGIN
    # TODO: Once categories are working and can be compiled, use that instead of the display name

    ####
    # Cascade Shadow Map settings
    ####

    @editable:
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
    @doc("How far, in centimeters, cascaded shadow map dynamic shadows will cover, measured in units from the camera. A value of 0 disables the dynamic shadow")
    @category("Epic Internal")
    DynamicShadowDistance<native><epic_internal>:float = 40000.0

    @editable_slider(int):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        MinValue := option{0}
        MaxValue := option{4}
    @doc("Number of cascades to split the view frustum into for the whole scene dynamic shadow")
    @category("Epic Internal")
    NumDynamicShadowCascades<native><epic_internal>:int = 4

    @editable_slider(float):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        MinValue := option{1.0}
        MaxValue := option{4.0}
    @doc("Controls whether the cascades are distributed closer to the camera (larger exponent) or further from the camera (smaller exponent)")
    @category("Epic Internal")
    CascadeDistributionExponent<native><epic_internal>:float = 3.0

    @editable_slider(float):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        MinValue := option{0.0}
        MaxValue := option{0.3}
    @doc("Proportion of the fade region between cascades")
    @category("Epic Internal")
    CascadeTransitionFraction<native><epic_internal>:float = 0.1

    @editable_slider(float):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        MinValue := option{0.0}
        MaxValue := option{1.0}
    @doc("Controls the size of the fade out region at the far extent of the dynamic shadow's influence")
    @category("Epic Internal")
    CascadeDistanceFadeoutFraction<native><epic_internal>:float = 0.1

    @editable_slider(int):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        MinValue := option{0}
        MaxValue := option{4}
    @doc("The number of cascades between DynamicShadowDistance and FarShadowDistance that are covered by Far Shadow Cascades, or zero to disable far shadow cascades")
    @category("Epic Internal")
    FarShadowCascadeCount<native><epic_internal>:int = 0

    @editable:
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
    @doc("Distance, in centimeters, at which the far shadow cascade should end")
    @category("Epic Internal")
    FarShadowDistance<native><epic_internal>:float = 30000.0

    ####
    # Light Shaft settings
    ####

    @editable:
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
    @doc("Distance at which the far shadow cascade should end")
    @category("Epic Internal")
    EnableLightShaftOcclusion<native><epic_internal>:logic = false

    @editable:
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
    @doc("Controls how dark the occlusion masking is")
    @category("Epic Internal")
    OcclusionMaskDarkness<native><epic_internal>:float = 0.05

    @editable:
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
    @doc("Everything closer to the camera than this distance, measured in centimeters, will occlude light shafts")
    @category("Epic Internal")
    OcclusionDepthRange<native><epic_internal>:float = 100000.0

    # FN1 Internal Extensions END
    ###########################################################################
