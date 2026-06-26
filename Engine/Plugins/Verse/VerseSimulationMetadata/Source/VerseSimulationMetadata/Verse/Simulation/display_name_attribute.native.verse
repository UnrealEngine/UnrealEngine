# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_class @attribscope_data @attribscope_function @customattribhandler
display_name_attribute<epic_internal> := class<internal><computes>(attribute):
    DisplayName:string

display_name<epic_internal><constructor>(DisplayName:string)<computes> := display_name_attribute:
    DisplayName := DisplayName
