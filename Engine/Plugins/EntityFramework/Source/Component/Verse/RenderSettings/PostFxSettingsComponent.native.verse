# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Colors }
using { /Verse.org/Native }
using { /Verse.org/SpatialMath }
using { /Verse.org/Simulation }
using { /Verse.org/SceneGraph }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }
using { /UnrealEngine.com/Temporary/UI }

@doc("Change how postprocess effects are rendered.\n {
     }Settings are applied to any camera on the same entity.\n{
     }Alternatively, if this component is added to a render_settings_volume_component, \n{
     }then the settings are applied to any cameras within that volume.")
post_fx_settings_component<native><epic_internal> := class<epic_internal><final_super>(component, enableable):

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

    # Properties

    # FilmGrainIntensity
    @doc("Intensity of the Film Grain effect. Film Grain simulates the noise that is present in photographic film and digital sensors.\n {
        }The intensity value is a multiplier on the standard deviation of the noise distribution. A value of 0 means the effect is disabled.")
    @category("Epic Internal|Film Grain")
    @display_name("Intensity")
    var FilmGrainIntensity<epic_internal><getter(GetFilmGrainIntensity)><setter(SetFilmGrainIntensity)>:?float = external{}
    GetFilmGrainIntensity<private><native>(:accessor)<transacts>:?float
    SetFilmGrainIntensity<private><native>(:accessor, InValue:?float)<transacts>:void
    @editable_option(float):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        DefaultValue := option{0.0}
    @editable_slider(float):
        MinValue := option{0.0}
        MaxValue := option{1.0}
    @tool_tip("Intensity of the Film Grain effect. Film Grain simulates the noise that is present in photographic film and digital sensors.")
    @category("Epic Internal|Film Grain")
    @display_name("Intensity")
    @replicated("RepNotify")
    var _FilmGrainIntensity<private><native>:?float = false
    OnRep__FilmGrainIntensity<native>():void

    # FilmGrainScale
    @doc("Controls the size of the film grain on screen. At a resolution of 1920 by 1080, a scale of 1 implies one grain particle covers one pixel.")
    @category("Epic Internal|Film Grain")
    @display_name("Scale")
    var FilmGrainScale<epic_internal><getter(GetFilmGrainScale)><setter(SetFilmGrainScale)>:?vector2 = external{}
    GetFilmGrainScale<private><native>(:accessor)<transacts>:?vector2
    SetFilmGrainScale<private><native>(:accessor, InValue:?vector2)<transacts>:void
    @editable_option(vector2):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        #DefaultValue := option{(1.0,1.0)}
    #@editable_slider(vector2):
    #    MinValue := option{vector2{ X:=0.0, Y:=0.0 }}
    @doc("Controls the size of the film grain on screen.")
    @category("Epic Internal|Film Grain")
    @display_name("Scale")
    @replicated("RepNotify")
    var _FilmGrainScale<private><native>:?vector2 = false
    OnRep__FilmGrainScale<native>():void

    # FilmGrainTexture
    @doc("The noise texture that is used to simulate Film Grain. The values in this texture represent a noise distribution.\n{
        }The texture is overlayed on top of the image such that values above the mean brighten the image and values below the mean darken it.")
    @category("Epic Internal|Film Grain")
    @display_name("Texture")
    var FilmGrainTexture<epic_internal><getter(GetFilmGrainTexture)><setter(SetFilmGrainTexture)>:?texture = external{}
    GetFilmGrainTexture<private><native>(:accessor)<transacts>:?texture
    SetFilmGrainTexture<private><native>(:accessor, InValue:?texture)<transacts>:void
    @editable_option(texture):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        #DefaultValue := option{}
    @tool_tip("The noise texture that is used to simulate Film Grain")
    @category("Epic Internal|Film Grain")
    @display_name("Texture")
    @replicated("RepNotify")
    var _FilmGrainTexture<private><native>:?texture = false
    OnRep__FilmGrainTexture<native>():void

    # BloomIntensity
    @doc("Multiplier for the Bloom effect. Bloom simulates the 'bleeding' of light from bright areas in the image to the surroundings, as is often seen in real-world lenses.\n{
        }A value of 0 disables the Bloom effect. A value of 1 provides a physically plausable effect.")
    @category("Epic Internal|Bloom")
    @display_name("Intensity")
    var BloomIntensity<epic_internal><getter(GetBloomIntensity)><setter(SetBloomIntensity)>:?float = external{}
    GetBloomIntensity<private><native>(:accessor)<transacts>:?float
    SetBloomIntensity<private><native>(:accessor, InValue:?float)<transacts>:void
    @editable_option(float):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        DefaultValue := option{1.0}
    @editable_slider(float):
        MinValue := option{0.0}
        MaxValue := option{8.0}
    @tool_tip("Multiplier for the Bloom effect. Bloom simulates the 'bleeding' of light from bright areas in the image to the surroundings, as is often seen in real-world lenses.")
    @category("Epic Internal|Bloom")
    @display_name("Intensity")
    @replicated("RepNotify")
    var _BloomIntensity<private><native>:?float = false
    OnRep__BloomIntensity<native>():void

    # ChromaticAbberationIntensity
    @doc("Intensity of the Chromatic Aberration effect, also known as color fringe. This simulates an imperfection in real-world lenses, where different wavelengths are focused on slightly different spots on the sensor.\n{
        }The effect disperses wavelengths away from the center of the image, with an intensity proportional to the distance to the image center. \n{
        }A value of 1 roughly corresponds to a maximum fringe width of 1% of image size. A value of 0 disables the effect.")
    @category("Epic Internal|Chromatic Abberation")
    @display_name("Intensity")
    var ChromaticAbberationIntensity<epic_internal><getter(GetChromaticAbberationIntensity)><setter(SetChromaticAbberationIntensity)>:?float = external{}
    GetChromaticAbberationIntensity<private><native>(:accessor)<transacts>:?float
    SetChromaticAbberationIntensity<private><native>(:accessor, InValue:?float)<transacts>:void
    @editable_option(float):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        DefaultValue := option{0.0}
    @editable_slider(float):
        MinValue := option{0.0}
        MaxValue := option{5.0}
    @tool_tip("Intensity of the Chromatic Aberration effect, also known as color fringe. This simulates an imperfection in real-world lenses, where different wavelengths are focused on slightly different spots on the sensor.")
    @category("Epic Internal|Chromatic Abberation")
    @display_name("Intensity")
    @replicated("RepNotify")
    var _ChromaticAbberationIntensity<private><native>:?float = false
    OnRep__ChromaticAbberationIntensity<native>():void

    # DepthOfFieldEnabled
    @doc("When enabled, a postprocess effect is applied to simulate the blur of out-of-focus areas as seen in physical lenses.")
    @category("Epic Internal|Depth of Field")
    @display_name("Enabled")
    var DepthOfFieldEnabled<epic_internal><getter(GetDepthOfFieldEnabled)><setter(SetDepthOfFieldEnabled)>:?logic = external{}
    GetDepthOfFieldEnabled<private><native>(:accessor)<transacts>:?logic
    SetDepthOfFieldEnabled<private><native>(:accessor, InValue:?logic)<transacts>:void
    @editable_option(logic):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        DefaultValue := option{false}
    @tool_tip("When enabled, a postprocess effect is applied to simulate the blur of out-of-focus areas as seen in physical lenses.")
    @category("Epic Internal|Depth of Field")
    @display_name("Enabled")
    @replicated("RepNotify")
    var _DepthOfFieldEnabled<private><native>:?logic = false
    OnRep__DepthOfFieldEnabled<native>():void

    # LensFlareIntensity
    @doc("Brightness of the Lens Flare effect. This simulates an imperfection in real-world lenses, where bright lights reflect on the internal glass elements, causing colorful patterns to appear.\n{
        }The default intensity is 1. A value of 0 disables the effect.")
    @category("Epic Internal|Lens Flares")
    @display_name("Intensity")
    var LensFlareIntensity<epic_internal><getter(GetLensFlareIntensity)><setter(SetLensFlareIntensity)>:?float = external{}
    GetLensFlareIntensity<private><native>(:accessor)<transacts>:?float
    SetLensFlareIntensity<private><native>(:accessor, InValue:?float)<transacts>:void
    @editable_option(float):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        DefaultValue := option{1.0}
    @editable_slider(float):
        MinValue := option{0.0}
        MaxValue := option{16.0}
    @tool_tip("Brightness of the Lens Flare effect. This simulates an imperfection in real-world lenses, where bright lights reflect on the internal glass elements, causing colorful patterns to appear.")
    @category("Epic Internal|Lens Flares")
    @display_name("Intensity")
    @replicated("RepNotify")
    var _LensFlareIntensity<private><native>:?float = false
    OnRep__LensFlareIntensity<native>():void

    # VignetteIntensity
    @doc("Intensity of the Vignette effect. This simulates an imperfection in real-world lenses where the edges of the images appear darker than the center.\n{
        }The intensity acts as a multiplier on the opacity of the vignette overlay. A value of 0 disables the effect.")
    @category("Epic Internal|Vignette")
    @display_name("Intensity")
    var VignetteIntensity<epic_internal><getter(GetVignetteIntensity)><setter(SetVignetteIntensity)>:?float = external{}
    GetVignetteIntensity<private><native>(:accessor)<transacts>:?float
    SetVignetteIntensity<private><native>(:accessor, InValue:?float)<transacts>:void
    @editable_option(float):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        DefaultValue := option{1.0}
    @editable_slider(float):
        MinValue := option{0.0}
        MaxValue := option{1.0}
    @tool_tip("Intensity of the Vignette effect. This simulates an imperfection in real-world lenses where the edges of the images appear darker than the center.")
    @category("Epic Internal|Vignette")
    @display_name("Intensity")
    @replicated("RepNotify")
    var _VignetteIntensity<private><native>:?float = false
    OnRep__VignetteIntensity<native>():void

    # VignetteColor
    @doc("Tint of the vignette effect. Typically set to black, but can be adjusted for artistic effects.")
    @category("Epic Internal|Vignette")
    @display_name("Color")
    var VignetteColor<epic_internal><getter(GetVignetteColor)><setter(SetVignetteColor)>:?color = external{}
    GetVignetteColor<private><native>(:accessor)<transacts>:?color
    SetVignetteColor<private><native>(:accessor, InValue:?color)<transacts>:void
    @editable_option(color):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
    @tool_tip("Tint of the vignette effect. Typically set to black, but can be adjusted for artistic effects.")
    @category("Epic Internal|Vignette")
    @display_name("Color")
    @replicated("RepNotify")
    var _VignetteColor<private><native>:?color = false
    OnRep__VignetteColor<native>():void

    # SharpenIntensity
    @doc("Intensity of the postprocess image sharpening effect.\n{
        }A value of 0 disables the effect. A value of 1 implies 75% of the average energy in the neighboring pixels is subtracted from each pixel.")
    @category("Epic Internal|Image Effects")
    @display_name("Sharpen Intensity")
    var SharpenIntensity<epic_internal><getter(GetSharpenIntensity)><setter(SetSharpenIntensity)>:?float = external{}
    GetSharpenIntensity<private><native>(:accessor)<transacts>:?float
    SetSharpenIntensity<private><native>(:accessor, InValue:?float)<transacts>:void
    @editable_option(float):
        EditorIgnoreAccessSpecifiers := true
        EpicOnly := true
        DefaultValue := option{1.0}
    @editable_slider(float):
        MinValue := option{0.0}
        MaxValue := option{1.0}
    @tool_tip("Intensity of the postprocess image sharpening effect.")
    @category("Epic Internal|Image Effects")
    @display_name("Sharpen Intensity")
    @replicated("RepNotify")
    var _SharpenIntensity<private><native>:?float = false
    OnRep__SharpenIntensity<native>():void
