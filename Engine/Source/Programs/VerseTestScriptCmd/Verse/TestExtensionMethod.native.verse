# Copyright Epic Games, Inc. All Rights Reserved.
 
using{/Verse.org/Native}

@doc("Only here for testing digest of extension methods.")
(S:string).TakeExtension<public>(X:int):string= { for (I -> C : S, I < X) { C } }

(X:int).PlusTwo<public>(Y:int, Z:int):int = X + Y + Z
