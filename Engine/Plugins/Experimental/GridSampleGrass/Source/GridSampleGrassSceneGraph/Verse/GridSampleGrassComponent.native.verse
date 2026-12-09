# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@available{MinUploadedAtFNVersion := 4400}
GridSampleGrass<epic_internal> := module:
    @doc("A reusable asset containing Grid Sample Grass appearance settings.")
    grid_sample_grass_preset<native><epic_internal> := class<epic_internal><computes><final>(asset){}

    @doc("Editor-authored grass settings. Runtime Verse code changes appearance by assigning Preset.")
    @import_as("/Script/GridSampleGrass.FGridSampleGrassTuning")
    grid_sample_grass_tuning<native><epic_internal> := struct<concrete>{}

    MakeDefaultTuning<native><epic_internal>()<converges>:grid_sample_grass_tuning

    @doc("Editor-authored coverage points. Runtime Verse construction or editing of this outline is not exposed.")
    @replicatable
    @import_as("/Script/GridSampleGrassSceneGraph.FGridSampleGrassEntityOutline")
    grid_sample_grass_outline<native><epic_internal> := struct<concrete>{}

    @doc("Grows grass inside an entity outline or rectangle. Patches with matching settings share one grass field.")
    grid_sample_grass_component<native><epic_internal> := class<final_super>(component, enableable):

        OnInitializedInternal<native><override>():void
        OnUninitializingInternal<native><override>():void
        OnAddedToSceneInternal<native><override>():void
        OnRemovingFromSceneInternal<native><override>():void

        @doc("Shared grass appearance. Assign a preset to change appearance at runtime. Clearing it restores editor-authored local tuning.")
        var Preset<epic_internal><getter(GetPreset)><setter(SetPreset)>:?grid_sample_grass_preset = external{}
        GetPreset<private><native>(:accessor)<transacts>:?grid_sample_grass_preset
        SetPreset<private><native>(:accessor, Value:?grid_sample_grass_preset)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Preset")
        @tool_tip("Use a shared grass preset, or leave empty to edit this component's own tuning.")
        @replicated("RepNotify")
        var _Preset<private><native>:?grid_sample_grass_preset = false
        OnRep__Preset<native>():void

        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Tuning")
        @tool_tip("Local grass settings. A selected preset supplies these settings instead.")
        # Saved with the entity. Runtime native tuning changes are not replicated.
        var _Tuning<private><native>:grid_sample_grass_tuning = MakeDefaultTuning()

        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Custom Outline")
        @tool_tip("A closed outline in local centimeters. With points present, this replaces owner bounds and manual dimensions.")
        @replicated("RepNotify")
        var _Outline<private><native>:grid_sample_grass_outline = grid_sample_grass_outline{}
        OnRep__Outline<native>():void

        @doc("Fits an empty outline to descendant mesh bounds. Manual dimensions apply when no usable meshes exist.")
        var UseOwnerBounds<epic_internal><getter(GetUseOwnerBounds)><setter(SetUseOwnerBounds)>:logic = external{}
        GetUseOwnerBounds<private><native>(:accessor)<transacts>:logic
        SetUseOwnerBounds<private><native>(:accessor, Value:logic)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Use Owner Bounds")
        @tool_tip("Fit the rectangle to the entity's meshes and their children. With no mesh bounds, use the manual dimensions.")
        @replicated("RepNotify")
        var _UseOwnerBounds<private><native>:logic = true
        OnRep__UseOwnerBounds<native>():void

        @doc("Shows this grass patch.")
        Enable<native><override>():void
        @doc("Hides this grass patch without removing its settings or outline.")
        Disable<native><override>():void
        @doc("Succeeds when this patch is enabled. Scene membership also determines whether it can render.")
        IsEnabled<native><override>()<decides><transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Enabled")
        @tool_tip("Show this grass patch.")
        @replicated("RepNotify")
        var _Enabled<private><native>:logic = true
        OnRep__Enabled<native>():void

        @doc("Half the manual width in centimeters, before entity scale. Used when no outline or owner bounds apply.")
        var HalfWidthCm<epic_internal><getter(GetHalfWidthCm)><setter(SetHalfWidthCm)>:float = external{}
        GetHalfWidthCm<private><native>(:accessor)<transacts>:float
        SetHalfWidthCm<private><native>(:accessor, Value:float)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Half Width (cm)")
        @tool_tip("Half the local width. Entity and parent scale also affect the patch.")
        @replicated("RepNotify")
        var _HalfWidthCm<private><native>:float = 10000.0
        OnRep__HalfWidthCm<native>():void

        @doc("Half the manual depth in centimeters, before entity scale. Used when no outline or owner bounds apply.")
        var HalfDepthCm<epic_internal><getter(GetHalfDepthCm)><setter(SetHalfDepthCm)>:float = external{}
        GetHalfDepthCm<private><native>(:accessor)<transacts>:float
        SetHalfDepthCm<private><native>(:accessor, Value:float)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Half Depth (cm)")
        @tool_tip("Half the local depth. Entity and parent scale also affect the patch.")
        @replicated("RepNotify")
        var _HalfDepthCm<private><native>:float = 10000.0
        OnRep__HalfDepthCm<native>():void

        @doc("Uses Landscape terrain heights instead of the entity plane. Shown as Enable Heightmap in the editor.")
        var UseLandscapeHeight<epic_internal><getter(GetUseLandscapeHeight)><setter(SetUseLandscapeHeight)>:logic = external{}
        GetUseLandscapeHeight<private><native>(:accessor)<transacts>:logic
        SetUseLandscapeHeight<private><native>(:accessor, Value:logic)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Enable Heightmap")
        @tool_tip("Grow on Landscape terrain instead of this entity plane.")
        @replicated("RepNotify")
        var _UseLandscapeHeight<private><native>:logic = false
        OnRep__UseLandscapeHeight<native>():void

        @doc("Hides this patch for any camera below the field, for example a replay camera under a pitch. Ignored on Landscape terrain.")
        var HideBelowField<epic_internal><getter(GetHideBelowField)><setter(SetHideBelowField)>:logic = external{}
        GetHideBelowField<private><native>(:accessor)<transacts>:logic
        SetHideBelowField<private><native>(:accessor, Value:logic)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Hide Below Field")
        @tool_tip("Hide this grass for any camera below the field. Ignored on Landscape terrain.")
        @replicated("RepNotify")
        var _HideBelowField<private><native>:logic = false
        OnRep__HideBelowField<native>():void

        @doc("The grass hides once the camera drops below this height, in centimeters, above the nearest grass surface. Negative lets the camera dip under the surface first.")
        var HideBelowFieldOffsetCm<epic_internal><getter(GetHideBelowFieldOffsetCm)><setter(SetHideBelowFieldOffsetCm)>:float = external{}
        GetHideBelowFieldOffsetCm<private><native>(:accessor)<transacts>:float
        SetHideBelowFieldOffsetCm<private><native>(:accessor, Value:float)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Hide Below Field Offset (cm)")
        @tool_tip("The grass hides once the camera drops below this height above the nearest grass surface. Negative lets the camera dip under the surface first.")
        @replicated("RepNotify")
        var _HideBelowFieldOffsetCm<private><native>:float = 0.0
        OnRep__HideBelowFieldOffsetCm<native>():void
