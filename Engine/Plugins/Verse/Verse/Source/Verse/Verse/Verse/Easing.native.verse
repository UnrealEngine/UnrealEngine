# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native } # For the doc attribute

@available{MinUploadedAtFNVersion := 4100}
Easing<public> := module:
    # Internal CubicBezier function used for the various easing variants
    CubicBezierInterpInternal<internal><native>(Value:float, X1:float, Y1:float, X2:float, Y2:float)<reads>:float
    
    # Additional manual capture class as BPVM does not support local functions
    @cpp_name("verse::cubic_bezier_capture_internal")
    cubic_bezier_capture_internal<internal><native> := class<internal>:
        X1<internal><native>:float
        Y1<internal><native>:float
        X2<internal><native>:float
        Y2<internal><native>:float
        Evaluate<internal><native_callable>(Value:float)<reads>:float =
            CubicBezierInterpInternal(Value, X1, Y1, X2, Y2)
    
    @doc("Make a cubic bezier interpolation function.")
    @experimental
    @available{MinUploadedAtFNVersion := 4100}
    CubicBezier<public><native>(X1:float, Y1:float, X2:float, Y2:float)<converges>:type{_(:float)<reads>:float}
    
    @doc("Linear interpolation function. `Linear` animations move at a constant speed.")
    @experimental
    @available{MinUploadedAtFNVersion := 4100}
    Linear<public><native_callable>(Value:float)<reads><predicts>:float =
        Value
    
    @doc("Ease interpolation function. `Ease` animations start slowly, speed up, then end slowly. The speed of the animation is slightly slower at the end than the start.")
    @experimental
    @available{MinUploadedAtFNVersion := 4100}
    Ease<public><native_callable>(Value:float)<reads>:float =
        CubicBezierInterpInternal(Value, 0.25, 0.1, 0.25, 1.0)
    
    @doc("Ease-in interpolation function. `EaseIn` animations start slow, then speed up towards the end.")
    @experimental
    @available{MinUploadedAtFNVersion := 4100}
    EaseIn<public><native_callable>(Value:float)<reads>:float =
        CubicBezierInterpInternal(Value, 0.42, 0.0, 1.0, 1.0)
    
    @doc("Ease-out interpolation function. `EaseOut` animations start fast, then slow down towards the end.")
    @experimental
    @available{MinUploadedAtFNVersion := 4100}
    EaseOut<public><native_callable>(Value:float)<reads>:float =
        CubicBezierInterpInternal(Value, 0.0, 0.0, 0.58, 1.0)
    
    @doc("Ease-in-out interpolation function. `EaseInOut` animations are similar to `Ease` but the start and end animation speed is symmetric.")
    @experimental
    @available{MinUploadedAtFNVersion := 4100}
    EaseInOut<public><native_callable>(Value:float)<reads>:float =
        CubicBezierInterpInternal(Value, 0.42, 0.0, 0.58, 1.0)