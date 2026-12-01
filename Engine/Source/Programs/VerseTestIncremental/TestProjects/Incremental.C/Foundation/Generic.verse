# Copyright Epic Games, Inc. All Rights Reserved.

# Parametric functions and a parametric class.

First<public>(Values:[]t where t:type)<decides><computes>:t = Values[0]

Pair<public>(A:t, B:u where t:type, u:type)<computes>:tuple(t, u) = (A, B)

stack<public>(t:type) := class:
    Elements<public>:[]t = array{}

    Push<public>(X:t)<transacts>:stack(t) = stack(t){Elements := Elements + array{X}}

    Top<public>()<decides><transacts>:t = Elements[Elements.Length - 1]
