# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Implemented by classes that allow users to cancel an operation. For example, calling {
     }`subscribable.Subscribe` with a callback returns a `cancelable` object. Calling `Cancel` {
     }on the return object unsubscribes the callback.")
@cpp_name("verse::cancelable")
cancelable<public><native> := interface:
    @doc("Prevents any current or future work from completing.")
    Cancel<public><native_callable>()<transacts>:void
