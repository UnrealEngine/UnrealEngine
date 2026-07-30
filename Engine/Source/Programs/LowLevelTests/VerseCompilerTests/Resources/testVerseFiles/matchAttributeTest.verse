# Copyright Epic Games, Inc. All Rights Reserved.


BaseModule<public> := module:
    @attribscope_class  
    my_class_attrib := class(attribute):

    @attribscope_class  
    unused_attrib := class(attribute):

    TestModule<public> := module:

        no_attr_class := class:
            Value: float

        @my_class_attrib
        with_attr_class := class:
            Value: float
