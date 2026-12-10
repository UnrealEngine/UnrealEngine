# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using {/Verse.org/Native}

Print<public><native>(:string)<converges>:void

DebugBreak<public><native>()<converges>:void

NextTick<public><native>()<suspends>:void

create_field_test_class<public><native> := class:
    A<public>:int
    B<public>:int
    C<public>:int
