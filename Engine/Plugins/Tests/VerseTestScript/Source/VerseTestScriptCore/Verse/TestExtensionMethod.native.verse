# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
 
using{/Verse.org/Native}

@doc("Only here for testing digest of extension methods.")
(S:string).TakeExtension<public>(X:int):string= { for (I -> C : S, I < X) { C } }

(X:int).PlusTwo<public>(Y:int, Z:int):int = X + Y + Z
