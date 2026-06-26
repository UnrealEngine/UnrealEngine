# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_class @attribscope_data @attribscope_function @customattribhandler
display_priority_attribute<epic_internal> := class<internal><computes>(attribute):
    DisplayPriority:string

display_priority<epic_internal><constructor>(DisplayPriority:string)<computes> := display_priority_attribute:
    DisplayPriority := DisplayPriority
