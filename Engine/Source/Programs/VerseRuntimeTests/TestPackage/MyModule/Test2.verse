# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

test_class2 := module
{
    test2(param:int):int=
    {
        if (param < 3)
        {
            return (param)
        }
        else
        {
            return (test_class1.test1(param - 1))
        }
    }
}
