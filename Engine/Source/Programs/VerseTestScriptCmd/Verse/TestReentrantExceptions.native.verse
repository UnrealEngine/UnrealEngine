# Copyright Epic Games, Inc. All Rights Reserved.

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
