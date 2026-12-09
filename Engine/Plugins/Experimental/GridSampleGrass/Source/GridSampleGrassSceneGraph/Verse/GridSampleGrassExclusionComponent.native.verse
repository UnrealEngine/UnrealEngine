# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@available{MinUploadedAtFNVersion := 4400}
GridSampleGrass<epic_internal> := module:
    @doc("Where a grass exclusion gets its shape from.")
    grid_sample_grass_exclusion_shape<native><epic_internal> := enum<open>:
        @doc("Computes the shape from the visible meshes of the entity and everything below it, whenever they change. Use this for anything that tumbles, like a ball.")
        MeshFootprint
        @doc("Uses the authored outline, which moves with the entity. Use this for props that slide and turn on the ground.")
        CustomOutline

    @doc("How often the grass is updated while an exclusion moves. The two frame choices count rendered frames, so they follow the frame rate of each platform.")
    grid_sample_grass_exclusion_update_rate<native><epic_internal> := enum<open>:
        @doc("At most one update every 0.25 seconds, on every platform. Use this for props that rarely move.")
        FourTimesPerSecond
        @doc("One update every second frame, which is 30 a second at 60 FPS and 15 a second at 30 FPS. Half the cost of `EveryFrame`.")
        EverySecondFrame
        @doc("One update every frame, which is 60 a second at 60 FPS and 30 a second at 30 FPS. Use this for fast things the player watches, like a ball.")
        EveryFrame

    @doc("Clears every Grid Sample Grass field beneath this entity's meshes, regardless of preset. Descendant meshes can cover a whole prefab.")
    grid_sample_grass_exclusion_component<native><epic_internal> := class<final_super>(component, enableable):

        OnAddedToSceneInternal<native><override>():void
        OnRemovingFromSceneInternal<native><override>():void

        @doc("Enables grass exclusion beneath the selected meshes.")
        Enable<native><override>():void
        @doc("Stops excluding grass without removing this component's settings.")
        Disable<native><override>():void
        @doc("Succeeds when this exclusion is enabled.")
        IsEnabled<native><override>()<decides><transacts>:void

        # Keep the backing names so saved prefab settings survive API changes.
        @editable{EditorIgnoreAccessSpecifiers := true}
        @tool_tip("Remove grass beneath the selected meshes in every grass field.")
        @replicated("RepNotify")
        var Enabled<private><native>:logic = true
        OnRep_Enabled<native>():void

        @doc("Includes meshes on all descendant entities, so one exclusion can cover a whole prefab.")
        @deprecated{Message := "Exclusions always use the visible meshes of the entity and everything below it. This setting has no effect."}
        var IncludeDescendantMeshes<epic_internal><getter(GetIncludeDescendantMeshes)><setter(SetIncludeDescendantMeshes)>:logic = external{}
        GetIncludeDescendantMeshes<private><native>(:accessor)<transacts>:logic
        SetIncludeDescendantMeshes<private><native>(:accessor, Value:logic)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Include Descendants")
        @tool_tip("Includes meshes on all descendant entities, so one exclusion can cover a whole prefab.")
        @replicated("RepNotify")
        var IncludeDescendants<private><native>:logic = true
        OnRep_IncludeDescendants<native>():void

        @doc("Expands the footprint in centimeters. Negative values shrink it. At zero the grass stops at the shape itself.")
        var EdgeOffset<epic_internal><getter(GetEdgeOffset)><setter(SetEdgeOffset)>:float = external{}
        GetEdgeOffset<private><native>(:accessor)<transacts>:float
        SetEdgeOffset<private><native>(:accessor, Value:float)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Edge Offset (cm)")
        @tool_tip("Expands the footprint in centimeters. Negative values shrink it. At zero the grass stops at the shape itself.")
        @replicated("RepNotify")
        var EdgeOffsetCm<private><native>:float = 0.0
        OnRep_EdgeOffsetCm<native>():void

        @doc("Uses simple collision outlines when available, otherwise mesh bounds. Only applies when `Shape` is `MeshFootprint`.")
        @deprecated{Message := "Mesh footprints always use the tight shape. This setting has no effect."}
        var UseTightFootprint<epic_internal><getter(GetUseTightFootprint)><setter(SetUseTightFootprint)>:logic = external{}
        GetUseTightFootprint<private><native>(:accessor)<transacts>:logic
        SetUseTightFootprint<private><native>(:accessor, Value:logic)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Tight Footprint")
        @tool_tip("Uses simple collision outlines when available, otherwise mesh bounds. Only applies to the mesh footprint shape.")
        @replicated("RepNotify")
        var TightFootprint<private><native>:logic = true
        OnRep_TightFootprint<native>():void

        @doc("Selects whether the exclusion shape comes from the meshes (`MeshFootprint`) or the authored outline (`CustomOutline`).")
        var Shape<epic_internal><getter(GetShape)><setter(SetShape)>:grid_sample_grass_exclusion_shape = external{}
        GetShape<private><native>(:accessor)<transacts>:grid_sample_grass_exclusion_shape
        SetShape<private><native>(:accessor, Value:grid_sample_grass_exclusion_shape)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Shape")
        @tool_tip("Mesh Footprint computes the shape from the meshes. Custom Outline uses the outline points, which travel with the entity.")
        @replicated("RepNotify")
        var ShapeSource<private><native>:grid_sample_grass_exclusion_shape = grid_sample_grass_exclusion_shape.MeshFootprint
        OnRep_ShapeSource<native>():void

        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Custom Outline")
        @tool_tip("A closed outline in local centimeters, used when Shape is Custom Outline. It starts as a copy of the mesh footprint.")
        @replicated("RepNotify")
        var _Outline<private><native>:grid_sample_grass_outline = grid_sample_grass_outline{}
        OnRep__Outline<native>():void

        @doc("Selects how often the grass is updated while this entity moves: 4 times a second, every second frame, or every frame. Each update redraws every exclusion in the level, so use the two frame choices only for the few things that need them.")
        var UpdateRate<epic_internal><getter(GetUpdateRate)><setter(SetUpdateRate)>:grid_sample_grass_exclusion_update_rate = external{}
        GetUpdateRate<private><native>(:accessor)<transacts>:grid_sample_grass_exclusion_update_rate
        SetUpdateRate<private><native>(:accessor, Value:grid_sample_grass_exclusion_update_rate)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Update Rate")
        @tool_tip("How often the grass is updated while this entity moves: 4 times a second, every second frame, or every frame. Each update redraws every exclusion in the level, so use the two frame choices only for the few things that need them.")
        @replicated("RepNotify")
        var UpdateRateSetting<private><native>:grid_sample_grass_exclusion_update_rate = grid_sample_grass_exclusion_update_rate.FourTimesPerSecond
        OnRep_UpdateRateSetting<native>():void

        @doc("Keeps grass under elevated meshes whose bottom is farther than MaxGroundGap from the grass surface.")
        var OnlyAffectNearGround<epic_internal><getter(GetOnlyAffectNearGround)><setter(SetOnlyAffectNearGround)>:logic = external{}
        GetOnlyAffectNearGround<private><native>(:accessor)<transacts>:logic
        SetOnlyAffectNearGround<private><native>(:accessor, Value:logic)<transacts>:void
        @editable{EditorIgnoreAccessSpecifiers := true}
        @display_name("Only Near Ground")
        @tool_tip("Keeps grass under elevated meshes whose bottom is farther than MaxGroundGap from the grass surface.")
        @replicated("RepNotify")
        var OnlyNearGround<private><native>:logic = false
        OnRep_OnlyNearGround<native>():void

        @doc("Distance in centimeters from the grass surface to the mesh bottom where the cut starts as a point. The cut grows as the mesh comes down and reaches full size at `MaxGroundGap`. At `0.0`, or any value not above `MaxGroundGap`, the grass switches off at once, and so do outlines that bend around their own middle, like a U shape. Used when `OnlyAffectNearGround` is enabled.")
        var FadeStartGap<epic_internal><getter(GetFadeStartGap)><setter(SetFadeStartGap)>:float = external{}
        GetFadeStartGap<private><native>(:accessor)<transacts>:float
        SetFadeStartGap<private><native>(:accessor, Value:float)<transacts>:void
        @editable_number(float):
            EditorIgnoreAccessSpecifiers := true
            MinValue := option{0.0}
        @display_name("Fade Start Gap (cm)")
        @tool_tip("Distance in centimeters from the grass surface to the mesh bottom where the cut starts as a point. It grows as the mesh comes down and reaches full size at Max Ground Gap. At 0, or any value not above Max Ground Gap, the grass switches off at once, and so do outlines that bend around their own middle, like a U shape. Used when Only Near Ground is enabled.")
        @replicated("RepNotify")
        var FadeStartGapCm<private><native>:float = 0.0
        OnRep_FadeStartGapCm<native>():void

        @doc("Maximum distance in centimeters from the grass surface to the mesh bottom. Used when OnlyAffectNearGround is enabled.")
        var MaxGroundGap<epic_internal><getter(GetMaxGroundGap)><setter(SetMaxGroundGap)>:float = external{}
        GetMaxGroundGap<private><native>(:accessor)<transacts>:float
        SetMaxGroundGap<private><native>(:accessor, Value:float)<transacts>:void
        @editable_number(float):
            EditorIgnoreAccessSpecifiers := true
            MinValue := option{0.0}
        @display_name("Max Ground Gap (cm)")
        @tool_tip("Maximum distance in centimeters from the grass surface to the mesh bottom. Used when OnlyAffectNearGround is enabled.")
        @replicated("RepNotify")
        var MaxGroundGapCm<private><native>:float = 50.0
        OnRep_MaxGroundGapCm<native>():void
