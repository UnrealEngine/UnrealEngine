# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Classes whose UFunctions are checked by the VClass UFunction creation tests in VerseNativeTests.cpp.

inherited_method_interface := interface:
    InterfaceMethod():int = 1
    AbstractInterfaceMethod():int
    OverriddenInterfaceMethod():int = 2

inherited_method_base := class(inherited_method_interface):
    BaseMethod():int = 3
    OverriddenMethod():int = 4
    GrandchildOverriddenMethod():int = 5
    AbstractInterfaceMethod<override>():int = 6
    OverriddenInterfaceMethod<override>():int = 7
    ParamMethod(X:int):int = X
    UnsupportedParamMethod(X:?int):int = 0

inherited_method_child := class(inherited_method_base):
    OverriddenMethod<override>():int = 8
    AbstractInterfaceMethod<override>():int = 9

inherited_method_grandchild := class(inherited_method_child):
    GrandchildOverriddenMethod<override>():int = 10

inherited_method_introduced_interface := interface:
    IntroducedMethod():int = 11
    IntroducedAbstractMethod():int

inherited_method_introducing_child := class(inherited_method_base, inherited_method_introduced_interface):
    IntroducedAbstractMethod<override>():int = 12

inherited_method_derived_interface := interface(inherited_method_interface):
    DerivedInterfaceMethod():int = 13

inherited_method_derived_interface_class := class(inherited_method_derived_interface):
    AbstractInterfaceMethod<override>():int = 14
