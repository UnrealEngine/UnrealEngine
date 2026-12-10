# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

WeakMap := module:
    Identity<native_callable>(Arg:weak_map(int, int)):weak_map(int, int) = NativeIdentity(Arg)    
    NativeIdentity<native>(:weak_map(int, int)):weak_map(int, int)
