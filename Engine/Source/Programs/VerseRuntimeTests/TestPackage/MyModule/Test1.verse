# Copyright Epic Games, Inc. All Rights Reserved.

test_class1 := module
{
    test1(param:int):int=
    {
        if (param < 3)
        {
            return (param)
        }
        else
        {
            return (test_class2.test2(param - 1))
        }
    }
}
