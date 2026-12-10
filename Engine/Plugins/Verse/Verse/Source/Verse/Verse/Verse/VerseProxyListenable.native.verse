# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }


@available{MinUploadedAtFNVersion := 4300}
@doc("A listenable class that proxies to an inner implementation to prevent casting.")
@cpp_name("verse::proxy_listenable")
@predicts_compatible
proxy_listenable<native><public>(payload:type) := class<internal>(listenable(payload)):

    @doc("The inner listenable object, not exposed to any user of this class to prevent casting.")
    Inner<native><internal> : listenable(payload)

    @doc("Subscribe to the underlying listenable with the specified callback.{
         }Identical in behavior to subscribing to the underlying listenable directly if it were accessible.")
    Subscribe<override>(Callback(:payload):void)<transacts>:cancelable=
        Inner.Subscribe(Callback)

    @doc("Await the signal of the underlying listenable.{
         }Identical in behavior to awaiting the underlying listenable directly if it were accessible.")
    Await<override>()<suspends>:payload=
        Inner.Await()

# @todo: Should be <constructor> but native constructor functions are not yet supported (and native is required for converges)
@available{MinUploadedAtFNVersion := 4300}
@doc("Construct a new proxy listenable object by wrapping another listenable.")
MakeProxyListenable<native><public>(L : listenable(payload) where payload:type)<reads><converges> : proxy_listenable(payload)
