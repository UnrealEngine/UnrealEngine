# Copyright Epic Games, Inc. All Rights Reserved.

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
