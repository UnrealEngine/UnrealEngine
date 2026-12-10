# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Keeps derived test classes backed by UObjects on both runtimes.
iris_default_state_base<native><public> := class:
    Tag<native><public>:int = 0

iris_default_state_native_control<native><public> := class(iris_default_state_base):
    NativeValue<native><public>:float

# Reads raw double bits from the CDO. Replicated applies to the top-level member.
GetIrisDefaultStateFloatBits<public><native>(Object:iris_default_state_base, MemberPath:string, Replicated:logic)<transacts><decides>:int

# After the assertion commits, checks NativeValue after reloading the default delta over the inherited value.
AssertIrisDefaultStateRoundTrip<public><native>(Object:iris_default_state_base, Cooked:logic, ExpectedBits:int)<transacts>:void

# Returns the signed 64-bit representation of the single-member state hash.
GetIrisDefaultStateHash<public><native>(Object:iris_default_state_base)<transacts><decides>:int
