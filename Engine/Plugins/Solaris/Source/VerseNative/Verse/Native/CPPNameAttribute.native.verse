# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_class @attribscope_struct @attribscope_enum @attribscope_interface @attribscope_module
cpp_name_attribute<epic_internal> := class<internal><computes>(attribute):
    CPPName:string

cpp_name<epic_internal><constructor>(CPPName:string)<computes> := cpp_name_attribute:
    CPPName := CPPName
