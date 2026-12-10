# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /incremental.test/C/Foundation }
using { /incremental.test/C/Model }

# A type alias.
score<public> := int

boss<public> := class(entity):
    Phase<public>:int = 1

    Title<public>()<computes>:string = "Boss " + Name

Classify<public>(X:score)<computes>:string =
    case (X):
        0 => "zero"
        1 => "one"
        _ => "many"

Collect<public>(Values:[]int)<computes>:[]int =
    for (V : Values, V > 0):
        V.Squared()

Totals<public>(Scores:[string]score)<transacts>:score =
    var Sum:score = 0
    for (Name -> Value : Scores):
        set Sum += Value
    Sum

Describe<public>(M:monster)<transacts>:string = "{M.GetName()} at level {M.Level}"

Fight<public>(M:monster)<transacts>:int =
    M.TakeDamage(10, ?Critical := true)
    Stack := stack(int){}.Push(M.Health).Push(M.Power())
    Stack.Top[] or 0
