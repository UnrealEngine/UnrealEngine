# Copyright Epic Games, Inc. All Rights Reserved.
 
using { /Verse.org/Assets }
using { /Verse.org/Colors }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }
 
@doc("A range with a minimum and maximum value. For a value to fall inside of this range, the min value must be less than or equal to the max value.")
@experimental
@replicatable
float_range<native><public> := struct<concrete>:
 
    # The minimum value of the range. Must be less than or equal to Max for values to fall inside the range.
    Minimum<public><native>:float = 0.0
 
    # The maximum value of the range. Must be greater than or equal to Min for values to fall inside the range.
    @editable
    Maximum<public><native>:float = 0.0

@doc("Default empty message. Used to initialize `var Message`.")
@experimental
EmptyMessage<localizes>:message := ""

@doc("Used to render a string at the location of this entity.\n{
     }\n{
     }Dependencies:\n{
     }  * `transform_component` on the entity positions the `text_display_component`.")
@experimental
@deprecated{Message := "Use /Verse.org/SceneGraph/UI instead."}
text_display_component<native><epic_internal> := class<final_super>(component, enableable):
 
    # component interface
    OnInitializedInternal<native><override>():void
    OnAddedToSceneInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void
 
    @doc("Enable this object.")
    Enable<native><override>():void
 
    @doc("Disable this object.")
    Disable<native><override>():void
 
    @doc("Succeeds if the component is enabled, fails if it is disabled.")
    IsEnabled<native><override>()<decides><transacts>:void
 
    @editable{EditorIgnoreAccessSpecifiers := true}
    @doc("Whether or not to display text.")
    @replicated("RepNotify")
    var Enabled<private><native>:logic=true
 
    @experimental
    @editable
    @doc("Message to be displayed on the entity.")
    @replicated("RepNotify")
    var Message<public><native>:message = EmptyMessage

    @experimental
    @editable{EditorIgnoreAccessSpecifiers := true}
    @doc("The font with which to display the text.")
    @replicated("RepNotify")
    var Font<native>:font = MakeAsset(font, "/Engine/EngineFonts/RobotoDistanceField.RobotoDistanceField")
 
    @editable
    @doc("The color with which to display the text.")
    @replicated("RepNotify")
    var Color<public><native>:color = color{R:=1.0, G:=1.0, B:=1.0}
 
    @editable{EditorIgnoreAccessSpecifiers := true}
    @doc("Whether or not to display text.")
    @replicated("RepNotify")
    var VisibleDistance<private><native>:float_range = float_range{Minimum:=100.0, Maximum:=1000.0}
 
    @editable
    @doc("The time in seconds for the text to fully fade in.")
    @replicated("RepNotify")
    var FadeInTime<epic_internal><native>:float = 0.5
 
    @editable
    @doc("The time in seconds for the text to fully fade out.")
    @replicated("RepNotify")
    var FadeOutTime<epic_internal><native>:float = 0.5

    OnRep_Enabled<private><native>():void
    OnRep_Message<private><native>():void
    OnRep_Font<private><native>():void
    OnRep_Color<private><native>():void
    OnRep_VisibleDistance<private><native>():void
    OnRep_FadeInTime<private><native>():void
    OnRep_FadeOutTime<private><native>():void