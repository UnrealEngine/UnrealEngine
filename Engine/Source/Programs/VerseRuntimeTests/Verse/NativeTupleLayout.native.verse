# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# A native tuple member that native code accesses as a verse::tuple (Verse::TNativeTuple).  TNativeTuple nests the elements
# after the first in a Rest member, so (logic, logic, int), which is (bool, bool, int64), has the elements at the offsets
# 0, 8, and 16 (24 bytes).  A flat structure of the elements has them at 0, 1, and 8 (16 bytes).  The tuple structure the
# VM uses for the member must describe the native layout for Verse and C++ to see the same values.
native_tuple_layout<native> := class:
    var Value<native>:tuple(logic, logic, int) = (false, false, 0)

    GetFirst<native_callable>():logic = Value(0)
    GetSecond<native_callable>():logic = Value(1)
    GetThird<native_callable>():int = Value(2)

    SetValue<native_callable>(First:logic, Second:logic, Third:int):void =
        set Value = (First, Second, Third)
