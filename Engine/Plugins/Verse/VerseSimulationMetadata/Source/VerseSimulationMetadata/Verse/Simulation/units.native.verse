# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_data @customattribhandler
units_attribute<epic_internal> := class<internal><computes>(attribute):
    Unit:string

units<epic_internal><constructor>(Unit:string)<computes> := units_attribute:
    Unit := Unit

