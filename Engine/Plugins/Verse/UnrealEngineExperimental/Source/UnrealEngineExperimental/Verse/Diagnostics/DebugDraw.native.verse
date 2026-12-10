# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SpatialMath }
using { /Verse.org/Colors }

using { /UnrealEngine.com/Temporary }

# Range of debug draw utilities. 
# Users need only provide the minimal subset of optional parameters they care about, and sensible defaults will be provided for those which they do not specify.
#    
# Examples:
#
#     - Draws a sphere at the named location. Default draw parameters for color, duration, style. Default radius/segment count.
# DrawSphere(Pos)
#
#     - Draws a Red sphere at the named location. Duration/Style uses defaults. Default radius/segment count.
# DrawSphere(Pos, ?Color:=Colors.Red} 
#
#     - Draws a Red sphere at the named location. Draws a 2m radius red sphere of 1cm thickness. Duration uses defaults.
# DrawSphere(Pos, ?Color:=Colors.Red, ?Radius:= 200f, ?Thickness:= 1f} 
#
#     - Draws a sphere at the named location for an infinite duration.
# DrawSphere(Pos, ?DrawDurationPolicy:=debug_draw_duration_policy.Persistent) 
#
#     - Draws a sphere at the named location for a user specified finite duration.
# DrawSphere(Pos, ?DrawDurationPolicy:=debug_draw_duration_policy.FiniteDuration, ?Duration:=7.5f) 
#
#     - Draws a sphere at the named location for one frame.
# DrawSphere(Pos, ?DrawDurationPolicy:=debug_draw_duration_policy.SingleFrame) 


@doc("Enumerated presets for policies describing a desired draw duration.")
debug_draw_duration_policy<native><public> := enum:
    SingleFrame
    FiniteDuration
    Persistent

@doc("debug_draw_channel is the base class used to define debug draw channels.")
debug_draw_channel<native><public> := class<abstract>(){}

DefaultDebugDrawColor<internal> : color = NamedColors.Yellow
DefaultDebugDrawDurationPolicy<internal> : debug_draw_duration_policy = debug_draw_duration_policy.FiniteDuration
DefaultDebugDrawDuration<internal> : float = 5.0
# Default size of the shapes drawn by the debug_draw functions.
DefaultDebugDrawSize<internal> : float = 100.0
DefaultDebugDrawThickness<internal> : float = 0.0
DefaultDebugTextFontScale<internal> : float = 1.0

@doc("debug draw class to draw debug shapes on screen.")
debug_draw<native><public> := class:

    @doc("Channel will be used to clear specific debug draw.")
    Channel<native><public>:subtype(debug_draw_channel) := debug_draw_channel 
    
    @doc("Show Debug Draw for the channel for all users.")
    ShowChannel<native><public>()<transacts>:void

    @doc("Hide Debug Draw for the channel for all users.")
    HideChannel<native><public>()<transacts>:void

    @doc("Clears all debug draw for the channel.")
    ClearChannel<native><public>()<transacts>:void

    @doc("Clears all debug draw from this debug_draw instance.")
    Clear<native><public>()<transacts>:void

    @doc("Draws a sphere at the named location, and using the provided draw parameters.")
    DrawSphere<public>(Center:vector3, ?Radius:float = DefaultDebugDrawSize, ?Color:color = DefaultDebugDrawColor, ?NumSegments:int = 12, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawSphereImpl(Center, false, Radius, Color, NumSegments, Thickness, DrawDurationPolicy, Duration)

    @available{MinUploadedAtFNVersion := 4420}
    @doc("Draws a sphere at the named location, and using the provided draw parameters. When possible, the {
         }Visual Logger records this output on the debug track of `Context`.")
    DrawSphere<public>(Context:comparable, Center:vector3, ?Radius:float = DefaultDebugDrawSize, ?Color:color = DefaultDebugDrawColor, ?NumSegments:int = 12, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawSphereImpl(Center, option{Context}, Radius, Color, NumSegments, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a sphere at the named location, and using the provided draw parameters.")
    @deprecated{Message := "Use the `DrawSphere` overload taking `/Verse.org/SpatialMath` types instead."}
    DrawSphere<public>(Center:SpatialMath.vector3, ?Radius:float = DefaultDebugDrawSize, ?Color:color = DefaultDebugDrawColor, ?NumSegments:int = 12, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void = 
        DrawSphereImpl(SpatialMath.FromVector3(Center), false, Radius, Color, NumSegments, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a box at the named location, and using the provided draw parameters.")
    DrawBox<public>(Center:vector3, Rotation:rotation, ?Extent:vector3 = vector3{Forward := DefaultDebugDrawSize, Left := DefaultDebugDrawSize, Up := DefaultDebugDrawSize}, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawBoxImpl(Center, Rotation, false, Extent, Color, Thickness, DrawDurationPolicy, Duration)

    @available{MinUploadedAtFNVersion := 4420}
    @doc("Draws a box at the named location, and using the provided draw parameters. When possible, the {
         }Visual Logger records this output on the debug track of `Context`.")
    DrawBox<public>(Context:comparable, Center:vector3, Rotation:rotation, ?Extent:vector3 = vector3{Forward := DefaultDebugDrawSize, Left := DefaultDebugDrawSize, Up := DefaultDebugDrawSize}, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawBoxImpl(Center, Rotation, option{Context}, Extent, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a box at the named location, and using the provided draw parameters")
    @deprecated{Message := "Use the `DrawBox` overload taking `/Verse.org/SpatialMath` types instead."}
    DrawBox<public>(Center:SpatialMath.vector3, Rotation:SpatialMath.rotation, ?Extent:SpatialMath.vector3 = SpatialMath.vector3{X := DefaultDebugDrawSize, Y := DefaultDebugDrawSize, Z := DefaultDebugDrawSize}, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawBoxImpl(SpatialMath.FromVector3(Center), SpatialMath.FromRotation(Rotation), false, SpatialMath.FromVector3(Extent), Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a capsule at the named location, and using the provided draw parameters.")
    DrawCapsule<public>(Center:vector3, Rotation:rotation, ?Height:float = DefaultDebugDrawSize, ?Radius:float = 25.0, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawCapsuleImpl(Center, Rotation, false, Height, Radius, Color, Thickness, DrawDurationPolicy, Duration)

    @available{MinUploadedAtFNVersion := 4420}
    @doc("Draws a capsule at the named location, and using the provided draw parameters. When possible, the {
         }Visual Logger records this output on the debug track of `Context`.")
    DrawCapsule<public>(Context:comparable, Center:vector3, Rotation:rotation, ?Height:float = DefaultDebugDrawSize, ?Radius:float = 25.0, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawCapsuleImpl(Center, Rotation, option{Context}, Height, Radius, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a capsule at the named location, and using the provided draw parameters.")
    @deprecated{Message := "Use the `DrawCapsule` overload taking `/Verse.org/SpatialMath` types instead."}
    DrawCapsule<public>(Center:SpatialMath.vector3, Rotation:SpatialMath.rotation, ?Height:float = DefaultDebugDrawSize, ?Radius:float = 25.0, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
         DrawCapsuleImpl(SpatialMath.FromVector3(Center), SpatialMath.FromRotation(Rotation), false, Height, Radius, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a cone at the named location, and using the provided draw parameters.")
    DrawCone<public>(Origin:vector3, Direction:vector3, ?Height:float = DefaultDebugDrawSize, ?NumSides:int = 12, ?AngleWidthRadians:float = PiFloat / 4.0, ?AngleHeightRadians:float = PiFloat / 4.0, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawConeImpl(Origin, Direction, false, Height, NumSides, AngleWidthRadians, AngleHeightRadians, Color, Thickness, DrawDurationPolicy, Duration)

    @available{MinUploadedAtFNVersion := 4420}
    @doc("Draws a cone at the named location, and using the provided draw parameters. When possible, the {
         }Visual Logger records this output on the debug track of `Context`.")
    DrawCone<public>(Context:comparable, Origin:vector3, Direction:vector3, ?Height:float = DefaultDebugDrawSize, ?NumSides:int = 12, ?AngleWidthRadians:float = PiFloat / 4.0, ?AngleHeightRadians:float = PiFloat / 4.0, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawConeImpl(Origin, Direction, option{Context}, Height, NumSides, AngleWidthRadians, AngleHeightRadians, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a cone at the named location, and using the provided draw parameters.")
    @deprecated{Message := "Use the `DrawCone` overload taking `/Verse.org/SpatialMath` types instead."}
    DrawCone<public>(Origin:SpatialMath.vector3, Direction:SpatialMath.vector3, ?Height:float = DefaultDebugDrawSize, ?NumSides:int = 12, ?AngleWidthRadians:float = PiFloat / 4.0, ?AngleHeightRadians:float = PiFloat / 4.0, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawConeImpl(SpatialMath.FromVector3(Origin), SpatialMath.FromVector3(Direction), false, Height, NumSides, AngleWidthRadians, AngleHeightRadians, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a cylinder at the named location, and using the provided draw parameters.")
    DrawCylinder<public>(Start:vector3, End:vector3, ?NumSegments:int = 12, ?Radius:float = DefaultDebugDrawSize, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawCylinderImpl(Start, End, false, NumSegments, Radius, Color, Thickness, DrawDurationPolicy, Duration)

    @available{MinUploadedAtFNVersion := 4420}
    @doc("Draws a cylinder at the named location, and using the provided draw parameters. When possible, the {
         }Visual Logger records this output on the debug track of `Context`.")
    DrawCylinder<public>(Context:comparable, Start:vector3, End:vector3, ?NumSegments:int = 12, ?Radius:float = DefaultDebugDrawSize, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawCylinderImpl(Start, End, option{Context}, NumSegments, Radius, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a cylinder at the named location, and using the provided draw parameters.")
    @deprecated{Message := "Use the `DrawCylinder` overload taking `/Verse.org/SpatialMath` types instead."}
    DrawCylinder<public>(Start:SpatialMath.vector3, End:SpatialMath.vector3, ?NumSegments:int = 12, ?Radius:float = DefaultDebugDrawSize, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawCylinderImpl(SpatialMath.FromVector3(Start), SpatialMath.FromVector3(End), false, NumSegments, Radius, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a line from Start to End locations, and using the provided draw parameters.")
    DrawLine<public>(Start:vector3, End:vector3, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawLineImpl(Start, End, false, Color, Thickness, DrawDurationPolicy, Duration)

    @available{MinUploadedAtFNVersion := 4420}
    @doc("Draws a line from Start to End locations, and using the provided draw parameters. When possible, {
         }the Visual Logger records this output on the debug track of `Context`.")
    DrawLine<public>(Context:comparable, Start:vector3, End:vector3, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawLineImpl(Start, End, option{Context}, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a line from Start to End locations, and using the provided draw parameters.")
    @deprecated{Message := "Use the `DrawLine` overload taking `/Verse.org/SpatialMath` types instead."}
    DrawLine<public>(Start:SpatialMath.vector3, End:SpatialMath.vector3, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawLineImpl(SpatialMath.FromVector3(Start), SpatialMath.FromVector3(End), false, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a point at the named location, and using the provided draw parameters.")
    DrawPoint<public>(Position:vector3, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawPointImpl(Position, false, Color, Thickness, DrawDurationPolicy, Duration)

    @available{MinUploadedAtFNVersion := 4420}
    @doc("Draws a point at the named location, and using the provided draw parameters. When possible, the {
         }Visual Logger records this output on the debug track of `Context`.")
    DrawPoint<public>(Context:comparable, Position:vector3, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawPointImpl(Position, option{Context}, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a point at the named location, and using the provided draw parameters.")
    @deprecated{Message := "Use the `DrawPoint` overload taking `/Verse.org/SpatialMath` types instead."}
    DrawPoint<public>(Position:SpatialMath.vector3, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawPointImpl(SpatialMath.FromVector3(Position), false, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws an arrow pointing from Start to End locations, and using the provided draw parameters.")
    DrawArrow<public>(Start:vector3, End:vector3, ?ArrowSize:float = 25.0, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawArrowImpl(Start, End, false, ArrowSize, Color, Thickness, DrawDurationPolicy, Duration)

    @available{MinUploadedAtFNVersion := 4420}
    @doc("Draws an arrow pointing from Start to End locations, and using the provided draw parameters. When {
         }possible, the Visual Logger records this output on the debug track of `Context`.")
    DrawArrow<public>(Context:comparable, Start:vector3, End:vector3, ?ArrowSize:float = 25.0, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawArrowImpl(Start, End, option{Context}, ArrowSize, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws an arrow pointing from Start to End locations, and using the provided draw parameters.")
    @deprecated{Message := "Use the `DrawArrow` overload taking `/Verse.org/SpatialMath` types instead."}
    DrawArrow<public>(Start:SpatialMath.vector3, End:SpatialMath.vector3, ?ArrowSize:float = 25.0, ?Color:color = DefaultDebugDrawColor, ?Thickness:float = DefaultDebugDrawThickness, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration)<transacts>:void =
        DrawArrowImpl(SpatialMath.FromVector3(Start), SpatialMath.FromVector3(End), false, ArrowSize, Color, Thickness, DrawDurationPolicy, Duration)

    @doc("Draws a 3D text using the provided draw parameters.")
    DrawText<public>(Text:string, Position:vector3, ?Color:color = DefaultDebugDrawColor, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration, ?FontScale:float = DefaultDebugTextFontScale, ?DrawDropShadow:logic = false)<transacts>:void =
        DrawTextImpl(Text, Position, false, Color, DrawDurationPolicy, Duration, FontScale, DrawDropShadow)

    @available{MinUploadedAtFNVersion := 4420}
    @doc("Draws a 3D text using the provided draw parameters. When possible, the Visual Logger records this {
         }output on the debug track of `Context`.")
    DrawText<public>(Context:comparable, Text:string, Position:vector3, ?Color:color = DefaultDebugDrawColor, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration, ?FontScale:float = DefaultDebugTextFontScale, ?DrawDropShadow:logic = false)<transacts>:void =
        DrawTextImpl(Text, Position, option{Context}, Color, DrawDurationPolicy, Duration, FontScale, DrawDropShadow)

    @doc("Draws a 3D text using the provided draw parameters.")
    @deprecated{Message := "Use the `DrawText` overload taking `/Verse.org/SpatialMath` types instead."}
    DrawText<public>(Text:string, Position:SpatialMath.vector3, ?Color:color = DefaultDebugDrawColor, ?DrawDurationPolicy:debug_draw_duration_policy = DefaultDebugDrawDurationPolicy, ?Duration:float = DefaultDebugDrawDuration, ?FontScale:float = DefaultDebugTextFontScale, ?DrawDropShadow:logic = false)<transacts>:void =
        DrawTextImpl(Text, SpatialMath.FromVector3(Position), false, Color, DrawDurationPolicy, Duration, FontScale, DrawDropShadow)

    # Native implementations of the Draw functions above. Every draw parameter is mandatory: the Verse functions own the defaults.
    # The context parameter is not named `Context` because that name is reserved in the generated native thunk.
    DrawSphereImpl<native><private>(Center:vector3, ContextObject:?comparable, Radius:float, Color:color, NumSegments:int, Thickness:float, DrawDurationPolicy:debug_draw_duration_policy, Duration:float)<transacts>:void
    DrawBoxImpl<native><private>(Center:vector3, Rotation:rotation, ContextObject:?comparable, Extent:vector3, Color:color, Thickness:float, DrawDurationPolicy:debug_draw_duration_policy, Duration:float)<transacts>:void
    DrawCapsuleImpl<native><private>(Center:vector3, Rotation:rotation, ContextObject:?comparable, Height:float, Radius:float, Color:color, Thickness:float, DrawDurationPolicy:debug_draw_duration_policy, Duration:float)<transacts>:void
    DrawConeImpl<native><private>(Origin:vector3, Direction:vector3, ContextObject:?comparable, Height:float, NumSides:int, AngleWidthRadians:float, AngleHeightRadians:float, Color:color, Thickness:float, DrawDurationPolicy:debug_draw_duration_policy, Duration:float)<transacts>:void
    DrawCylinderImpl<native><private>(Start:vector3, End:vector3, ContextObject:?comparable, NumSegments:int, Radius:float, Color:color, Thickness:float, DrawDurationPolicy:debug_draw_duration_policy, Duration:float)<transacts>:void
    DrawLineImpl<native><private>(Start:vector3, End:vector3, ContextObject:?comparable, Color:color, Thickness:float, DrawDurationPolicy:debug_draw_duration_policy, Duration:float)<transacts>:void
    DrawPointImpl<native><private>(Position:vector3, ContextObject:?comparable, Color:color, Thickness:float, DrawDurationPolicy:debug_draw_duration_policy, Duration:float)<transacts>:void
    DrawArrowImpl<native><private>(Start:vector3, End:vector3, ContextObject:?comparable, ArrowSize:float, Color:color, Thickness:float, DrawDurationPolicy:debug_draw_duration_policy, Duration:float)<transacts>:void
    DrawTextImpl<native><private>(Text:string, Position:vector3, ContextObject:?comparable, Color:color, DrawDurationPolicy:debug_draw_duration_policy, Duration:float, FontScale:float, DrawDropShadow:logic)<transacts>:void
