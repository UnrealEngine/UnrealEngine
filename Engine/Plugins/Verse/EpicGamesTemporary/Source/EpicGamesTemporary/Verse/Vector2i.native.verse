# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }

# JIRA: FORT-578258
#TODO: make as many of these `<converges>` once it is supported for non-`<native>` code.

UI<public> := module:
    @doc("2-dimensional vector with `int` components.")
    vector2i<native><public> := struct<concrete><computes><persistable><predicts>:
        @editable
        X<native><public><predicts>:int = 0

        @editable
        Y<native><public><predicts>:int = 0

    @doc("Returns the dot product of `V1` and `V2`.")
    @available{MinUploadedAtFNVersion := 4400}
    DotProduct<public>(V1:vector2i, V2:vector2i)<computes><predicts>:int=
        (V1.X * V2.X) + (V1.Y * V2.Y)

    @doc("Makes a `vector2i` that is component-wise equal to `V1` and `V2`.\n{
         }Fails if any component of `V1` does not equal the corresponding component of `V2`.")
    @available{MinUploadedAtFNVersion := 4400}
    Equals<public>(V1:vector2i, V2:vector2i)<decides><computes><predicts>:vector2i=
        vector2i{ X := V1.X=V2.X, Y:= V1.Y=V2.Y }

    @doc("Makes a `string` representation of `V`.")
    @available{MinUploadedAtFNVersion := 4400}
    ToString<public>(V:vector2i)<computes><predicts>:string=
        "\{x={V.X},y={V.Y}\}"

    @doc("Makes a `vector2i` by component-wise truncation of `V` to `ints`s.")
    @available{MinUploadedAtFNVersion := 4400}
    ToVector2i<public>(V:vector2)<reads><decides>:vector2i=
        vector2i{X:=Int[V.X], Y:=Int[V.Y]}

    @doc("Makes a `vector2i` by inverting the signs of `Operand`.")
    @available{MinUploadedAtFNVersion := 4400}
    prefix'-'<public>(Operand:vector2i)<computes><predicts>:vector2i=
        vector2i{X := -Operand.X, Y := -Operand.Y}

    @doc("Makes a `vector2i` by component-wise addition of `Left` and `Right`.")
    @available{MinUploadedAtFNVersion := 4400}
    operator'+'<public>(Left:vector2i, Right:vector2i)<computes><predicts>:vector2i=
        vector2i{X := Left.X + Right.X, Y := Left.Y + Right.Y}

    @doc("Makes a `vector2i` by component-wise subtraction of `Right` from `Left`.")
    @available{MinUploadedAtFNVersion := 4400}
    operator'-'<public>(Left:vector2i, Right:vector2i)<computes><predicts>:vector2i=
        vector2i{X := Left.X - Right.X, Y := Left.Y - Right.Y}

    @doc("Makes a `vector2i` by multiplying the components of `Left` by `Right`.")
    @available{MinUploadedAtFNVersion := 4400}
    operator'*'<public>(Left:vector2i, Right:int)<computes><predicts>:vector2i=
        vector2i{X := Left.X * Right, Y := Left.Y * Right}

    @doc("Makes a `vector2i` by multiplying the components of `Right` by `Left`.")
    @available{MinUploadedAtFNVersion := 4400}
    operator'*'<public>(Left:int, Right:vector2i)<computes><predicts>:vector2i=
        vector2i{X := Left * Right.X, Y := Left * Right.Y}

    # JIRA: FORT-578201
    # TODO: dot product, component-wise multiplication, etc.
