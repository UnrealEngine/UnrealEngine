# Copyright Epic Games, Inc. All Rights Reserved.

WeakMap := module:
    Identity<native_callable>(Arg:weak_map(int, int)):weak_map(int, int) = NativeIdentity(Arg)    
    NativeIdentity<native>(:weak_map(int, int)):weak_map(int, int)
