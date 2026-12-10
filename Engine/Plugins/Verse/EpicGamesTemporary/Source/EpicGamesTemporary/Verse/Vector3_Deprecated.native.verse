# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@deprecated{Message := "Use /Verse.org/SpatialMath instead."}
SpatialMath<public> := module:
    @doc("3-dimensional vector with `float` components.")
    @replicatable
    vector3<native><public> := struct<concrete><computes><persistable>:

        @editable
        X<native><public><predicts>:float = 0.0

        @editable
        Y<native><public><predicts>:float = 0.0

        @editable
        Z<native><public><predicts>:float = 0.0

    #TODO: Hide until verse supports type based extension functions and verse users can write: vector3.XAxis
    @doc("Makes a unit `vector3` pointing in the positive X axis (forward)")
    XAxis<epic_internal>()<computes>:vector3 =
        vector3{X:=1.0, Y:=0.0, Z:=0.0}

    #TODO: Hide until verse supports type based extension functions and verse users can write: vector3.YAxis
    @doc("Makes a unit `vector3` pointing in the positive Y axis (right)")
    YAxis<epic_internal>()<computes>:vector3 =
        vector3{X:=0.0, Y:=1.0, Z:=0.0}

    #TODO: Hide until verse supports type based extension functions and verse users can write: vector3.ZAxis
    @doc("Makes a unit `vector3` pointing in the positive Z axis (up)")
    ZAxis<epic_internal>()<computes>:vector3 =
        vector3{X:=0.0, Y:=0.0, Z:=1.0}

    #TODO: Hide until verse supports type based extension functions and verse users can write: vector3.Zero
    @doc("Makes a `vector3` with all components `0.0`.")
    Zero<epic_internal>()<computes>:vector3 =
        vector3{X:=0.0, Y:=0.0, Z:=0.0}

    #TODO: Hide until verse supports type based extension functions and verse users can write: vector3.Ones
    @doc("Makes a `vector3` with all components `1.0`.")
    Ones<epic_internal>()<computes>:vector3 =
        vector3{X:=1.0, Y:=1.0, Z:=1.0}

    @doc("Makes a `vector3` by inverting the `SurfaceNormal` component of `Direction`.\n{
         }Fails if `not SurfaceNormal.MakeUnitVector[]`.")
    ReflectVector<public>(Direction:vector3, SurfaceNormal:vector3)<reads><decides>:vector3=
        Direction.X <> 0.0 or Direction.Y <> 0.0 or Direction.Z <> 0.0
        SafeNormal := SurfaceNormal.MakeUnitVector[]
        Direction - 2 * DotProduct(Direction, SafeNormal) * SafeNormal

    @doc("Returns the dot product of `V1` and `V2`.")
    DotProduct<public>(V1:vector3, V2:vector3)<reads>:float=
        V1.X * V2.X + V1.Y * V2.Y + V1.Z * V2.Z

    @doc("Returns the cross product of `V1` and `V2`.")
    CrossProduct<public>(V1:vector3, V2:vector3)<reads>:vector3=
        vector3:
            X := V1.Y * V2.Z - V1.Z * V2.Y
            Y := V1.Z * V2.X - V1.X * V2.Z
            Z := V1.X * V2.Y - V1.Y * V2.X

    @doc("Returns the Euclidean distance between `V1` and `V2`.")
    Distance<public>(V1:vector3, V2:vector3)<reads>:float=
        (V2 - V1).Length()

    @doc("Returns the squared Euclidean distance between `V1` and `V2`.")
    DistanceSquared<public>(V1:vector3, V2:vector3)<reads>:float=
        (V2 - V1).LengthSquared()

    @doc("Returns the 2-D Euclidean distance between `V1` and `V2` by ignoring the difference in `Z`.")
    DistanceXY<public>(V1:vector3, V2:vector3)<reads>:float=
        (V2 - V1).LengthXY()

    @doc("Returns the squared 2-D Euclidean distance between `V1` and `V2` by ignoring their difference in `Z`.")
    DistanceSquaredXY<public>(V1:vector3, V2:vector3)<reads>:float=
        (V2 - V1).LengthSquaredXY()

    # JIRA: SOL-4274
    # The underlying implementation in FMath TVector<T>::Normalize actually takes a tolerance
    # and uses length squared rather than absolute tolerance. We now use the same value in this verse impl, 
    # UE_DOUBLE_SMALL_NUMBER for tolerance.
    @doc("Makes a unit length `vector3` pointing in the same direction of `V`.\n{
         }Fails if `V.IsAlmostZero[] or not V.IsFinite[]`.")
    (V:vector3).MakeUnitVector<public>()<reads><decides>:vector3=
        V.IsFinite[]
        not V.IsAlmostZero[InternalTolerance]
        V / V.Length()

    @doc("Makes a `string` representation of `V`.")
    ToString<public>(V:vector3)<reads>:string=
        "\{x={V.X},y={V.Y},z={V.Z}\}"

    @doc("Returns the length of `V`.")
    (V:vector3).Length<public>()<reads>:float=
        Sqrt(V.LengthSquared())

    @doc("Returns the squared length of `V`.")
    (V:vector3).LengthSquared<public>()<computes><predicts>:float=
        (V.X*V.X + V.Y*V.Y + V.Z*V.Z)

    @doc("Returns the length of `V` as if `V.Z = 0.0`.")
    (V:vector3).LengthXY<public>()<reads>:float=
        Sqrt(V.LengthSquaredXY())

    @doc("Returns the squared length of `V` as if `V.Z = 0.0`.")
    (V:vector3).LengthSquaredXY<public>()<reads>:float=
        (V.X*V.X + V.Y*V.Y)

    # JIRA: FORT-576882
    @doc("Used to linearly interpolate/extrapolate between `From` (when `Parameter = 0.0`) {
         }and `To` (when `Parameter = 1.0`). Expects that all arguments are finite.\n{
         }Returns `From*(1 - Parameter) + To*Parameter`.")
    Lerp<public>(From:vector3, To:vector3, Parameter:float)<reads>:vector3:=
        vector3{X:=Lerp(From.X, To.X, Parameter), Y:=Lerp(From.Y, To.Y, Parameter), Z:=Lerp(From.Z, To.Z, Parameter)}

    @doc("Makes a `vector3` by inverting the signs of `Operand`.")
    prefix'-'<public>(Operand:vector3)<computes>:vector3=
        vector3{X := -Operand.X, Y := -Operand.Y, Z := -Operand.Z}

    @doc("Makes a `vector3` by component-wise addition of `L` and `R`.")
    operator'+'<public>(L:vector3, R:vector3)<computes>:vector3=
        vector3{X := L.X + R.X, Y := L.Y + R.Y, Z := L.Z + R.Z}

    @doc("Makes a `vector3` by component-wise subtraction of `R` from `L`.")
    operator'-'<public>(L:vector3, R:vector3)<computes>:vector3=
        vector3{X := L.X - R.X, Y := L.Y - R.Y, Z := L.Z - R.Z}

    @doc("Makes a `vector3` by component-wise multiplication of `L` and `R`.")
    operator'*'<public>(L:vector3, R:vector3)<computes>:vector3=
        vector3{X := L.X * R.X, Y := L.Y * R.Y, Z := L.Z * R.Z}

    @doc("Makes a `vector3` by multiplying the components of `L` by `R`.")
    operator'*'<public>(L:vector3, R:float)<computes>:vector3=
        vector3{X := L.X * R, Y := L.Y * R, Z := L.Z * R}

    @doc("Makes a `vector3` by multiplying the components of `R` by `L`.")
    operator'*'<public>(L:float, R:vector3)<computes>:vector3=
        vector3{X := L * R.X, Y := L * R.Y, Z := L * R.Z}

    @doc("Makes a `vector3` by dividing the components of `L` by `R`.")
    operator'/'<public>(L:vector3, R:float)<computes>:vector3=
        vector3{X := L.X / R, Y := L.Y / R, Z := L.Z / R}

    @doc("Makes a `vector3` by component-wise division of `L` by `R`.")
    operator'/'<public>(L:vector3, R:vector3)<computes>:vector3=
        vector3{X := L.X / R.X, Y := L.Y / R.Y, Z := L.Z / R.Z}

    @doc("Returns `V` if all components are finite.\n{
         }Fails if any of the components are not finite.")
    (V:vector3).IsFinite<public>()<decides><computes>:vector3=
        vector3{X:=V.X.IsFinite[], Y:=V.Y.IsFinite[], Z:=V.Z.IsFinite[]}

    # JIRA: FORT-576882
    #TODO: consider what happens with Inf and NaN.

    @doc("Succeeds when each component of `V` is within `AbsoluteTolerance` of `0.0`.")
    (V:vector3).IsAlmostZero<public>(AbsoluteTolerance:float)<decides><computes>:void=
        Abs(V.X) <= AbsoluteTolerance and Abs(V.Y) <= AbsoluteTolerance and Abs(V.Z) <= AbsoluteTolerance

    @doc("Succeeds when each component of `V1` and `V2` are within `AbsoluteTolerance` of each other.")
    IsAlmostEqual<public>(V1:vector3, V2:vector3, AbsoluteTolerance:float)<decides><computes>:void=
        Abs(V1.X - V2.X) <= AbsoluteTolerance and Abs(V1.Y - V2.Y) <= AbsoluteTolerance and Abs(V1.Z - V2.Z) <= AbsoluteTolerance