# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

verse_vm_todo
{
ReentrantExceptions<public> := module:
    RaiseBlueprintException<native><public>():void
    CallReentrantCallback<public><native_callable>(N:int):void =
        if (N = 0):
            RaiseBlueprintException()
        else:
            CallReentrant(N - 1)
    CallReentrant<public><native>(N:int):void
}
