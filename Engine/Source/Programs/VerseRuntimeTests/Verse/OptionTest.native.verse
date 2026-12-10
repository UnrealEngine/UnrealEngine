# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

option_test_helper<native> := class {}

option_test<native> := class:

    # Test optionals that refer to objects
    MaybeHelper<native>:?option_test_helper = option{option_test_helper{}}
    MaybeMaybeHelperSet<native>:??option_test_helper = option{option{option_test_helper{}}}
    MaybeMaybeHelperUnset<native>:??option_test_helper = false

verse_vm_only{
MakeOptionTest<native_callable>():option_test = option_test{}
} #verse_vm_only
