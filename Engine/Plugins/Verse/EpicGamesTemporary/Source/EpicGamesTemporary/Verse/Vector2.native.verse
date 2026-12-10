# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

UI<public> := module:
    InternalTolerance<internal>:float= 0.00000001

    @doc("2-dimensional vector with `float` components.")
    @replicatable
    vector2<native><public>  := struct<concrete><computes><persistable><predicts>:
        @editable
        X<native><public><predicts>:float = 0.0

        @editable
        Y<native><public><predicts>:float = 0.0

    @doc("Makes a `vector2` by inverting the `SurfaceNormal` component of `Direction`.\n{
         }Fails if `not SurfaceNormal.MakeUnitVector[]`.")
    @available{MinUploadedAtFNVersion := 4400}
    ReflectVector<public>(Direction:vector2, SurfaceNormal:vector2)<reads><decides>:vector2=
        Direction.X <> 0.0 or Direction.Y <> 0.0
        SafeNormal := SurfaceNormal.MakeUnitVector[]
        Direction - 2 * DotProduct(Direction, SafeNormal) * SafeNormal

    @doc("Returns the dot product of `V1` and `V2`.")
    @available{MinUploadedAtFNVersion := 4400}
    DotProduct<public>(V1:vector2, V2:vector2)<reads>:float=
        V1.X * V2.X + V1.Y * V2.Y

    @doc("Returns the Euclidean distance between `V1` and `V2`.")
    @available{MinUploadedAtFNVersion := 4400}
    Distance<public>(V1:vector2, V2:vector2)<reads>:float=
        (V2 - V1).Length()

    @doc("Returns the squared Euclidean distance between `V1` and `V2`.")
    @available{MinUploadedAtFNVersion := 4400}
    DistanceSquared<public>(V1:vector2, V2:vector2)<reads>:float=
        (V2 - V1).LengthSquared()

    # JIRA: SOL-4274
    # TODO: check tolerance/threshold/overflow.
    @doc("Makes a unit length `vector2` pointing in the same direction of `V`.\n{
         }Fails if `V.IsAlmostZero[] or not V.IsFinite[]`.")
    @available{MinUploadedAtFNVersion := 4400}
    (V:vector2).MakeUnitVector<public>()<reads><decides>:vector2=
        V.IsFinite[]
        not V.IsAlmostZero[InternalTolerance]
        V / V.Length()

    @doc("Returns the length of `V`.")
    @available{MinUploadedAtFNVersion := 4400}
    (V:vector2).Length<public>()<reads>:float=
        Sqrt(V.LengthSquared())

    @doc("Returns the squared length of `V`.")
    @available{MinUploadedAtFNVersion := 4400}
    (V:vector2).LengthSquared<public>()<reads>:float=
        DotProduct(V, V)

    # JIRA: SOL-4274
    # TODO: check non-Finite parameters.
    @doc("Used to linearly interpolate/extrapolate between `From` (when `Parameter = 0.0`) {
         }and `To` (when `Parameter = 1.0`). Expects that all arguments are finite.\n{
         }Returns `From*(1 - Parameter) + To*Parameter`.")
    @available{MinUploadedAtFNVersion := 4400}
    Lerp<public>(From:vector2, To:vector2, Parameter:float)<reads>:vector2:=
        vector2{X:=Lerp(From.X, To.X, Parameter), Y:=Lerp(From.Y, To.Y, Parameter)}

    @doc("Makes a `string` representation of `V`.")
    @available{MinUploadedAtFNVersion := 4400}
    ToString<public>(V:vector2)<reads>:string=
        "\{x={V.X},y={V.Y}\}"

    @doc("Makes a `vector2` by inverting the signs of `Operand`.")
    @available{MinUploadedAtFNVersion := 4400}
    prefix'-'<public>(Operand:vector2)<computes><predicts>:vector2=
        vector2{X := -Operand.X, Y := -Operand.Y}

    @doc("Makes a `vector2` by component-wise addition of `Left` and `Right`.")
    @available{MinUploadedAtFNVersion := 4400}
    operator'+'<public>(Left:vector2, Right:vector2)<computes><predicts>:vector2=
        vector2{X := Left.X + Right.X, Y := Left.Y + Right.Y}

    @doc("Makes a `vector2` by component-wise subtraction of `Right` from `Left`.")
    @available{MinUploadedAtFNVersion := 4400}
    operator'-'<public>(Left:vector2, Right:vector2)<computes><predicts>:vector2=
        vector2{X := Left.X - Right.X, Y := Left.Y - Right.Y}

    @doc("Makes a `vector2` by component-wise multiplication of `Left` and `Right`.")
    @available{MinUploadedAtFNVersion := 4400}
    operator'*'<public>(Left:vector2, Right:float)<computes><predicts>:vector2=
        vector2{X := Left.X * Right, Y := Left.Y * Right}

    @doc("Makes a `vector2` by multiplying the components of `Right` by `Left`.")
    @available{MinUploadedAtFNVersion := 4400}
    operator'*'<public>(Left:float, Right:vector2)<computes><predicts>:vector2=
        vector2{X := Left * Right.X, Y := Left * Right.Y}

    @doc("Makes a `vector2` by dividing the components of `Left` by `Right`.")
    @available{MinUploadedAtFNVersion := 4400}
    operator'/'<public>(Left:vector2, Right:float)<computes><predicts>:vector2=
        vector2{X := Left.X / Right, Y := Left.Y / Right}

    @doc("Makes a `vector2` by component-wise division of `Left` by `Right`.")
    @available{MinUploadedAtFNVersion := 4400}
    operator'/'<public>(Left:vector2, Right:vector2)<computes><predicts>:vector2=
        vector2{X := Left.X / Right.X, Y := Left.Y / Right.Y}

    @doc("Makes a `vector2` by converting the components of `V` to `float`s.")
    @available{MinUploadedAtFNVersion := 4400}
    ToVector2<public>(V:vector2i)<transacts>:vector2=
        vector2{ X := V.X*1.0, Y := V.Y*1.0 }

    @doc("Returns `V` if all components are finite.\n{
         }Fails if any of the components are not finite.")
    @available{MinUploadedAtFNVersion := 4400}
    (V:vector2).IsFinite<public>()<decides><computes>:vector2:=
        vector2{X:=V.X.IsFinite[], Y:=V.Y.IsFinite[]}

    # JIRA: FORT-576882
    #TODO: consider what happens with Inf and NaN.

    @doc("Succeeds when each component of `V` is within `AbsoluteTolerance` of `0.0`.")
    @available{MinUploadedAtFNVersion := 4400}
    (V:vector2).IsAlmostZero<public>(AbsoluteTolerance:float)<decides><computes>:void=
        Abs(V.X) <= AbsoluteTolerance and Abs(V.Y) <= AbsoluteTolerance

    @doc("Succeeds when each component of `V1` and `V2` are within `AbsoluteTolerance` of each other.")
    @available{MinUploadedAtFNVersion := 4400}
    IsAlmostEqual<public>(V1:vector2, V2:vector2, AbsoluteTolerance:float)<decides><computes>:void=
        Abs(V1.X - V2.X) <= AbsoluteTolerance and Abs(V1.Y - V2.Y) <= AbsoluteTolerance
