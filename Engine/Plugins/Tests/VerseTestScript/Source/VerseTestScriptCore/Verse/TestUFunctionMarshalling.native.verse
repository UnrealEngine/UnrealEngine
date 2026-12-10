# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

TestUFunctionMarshalling<public> := module:
    # Calls `UObject::CallFunctionByNameWithArguments` on `Obj`. The first token of `Command` is the Verse display name of the method.
    # Returns an empty string on success, otherwise an error message.
    CallUFunctionByName<public><native>(Obj:any, Command:string)<transacts>:string

    # Resolves the UObject and UFunction from the bound method `Func` and calls `CallFunctionByNameWithArguments` with `Arguments`.
    # Returns an empty string on success, otherwise an error message.
    CallMethodValue<public><native>(Func:any, Arguments:string)<transacts>:string
