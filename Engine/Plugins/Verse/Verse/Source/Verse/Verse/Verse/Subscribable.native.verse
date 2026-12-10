# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("A parametric interface implemented by events with a `payload` that can be subscribed to.\n{
     }Matched with `signalable.`")
@cpp_name("verse::subscribable")
subscribable<public><native>(t:type) := interface:
    @doc("Registers `Callback` to be invoked on matching calls to `signable.Signal`.\n{
         }Returns an unsubscriber object. Call `cancelable.Cancel` on the unsubscriber to unregister `Callback`.")
    Subscribe<public>(Callback(:t):void)<transacts>:cancelable

@doc("A parameterless interface implemented by events that can be subscribed to.")
subscribable<public>() := subscribable(tuple())
