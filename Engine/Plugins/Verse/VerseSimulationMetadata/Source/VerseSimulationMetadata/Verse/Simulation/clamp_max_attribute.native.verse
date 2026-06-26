# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_data @customattribhandler
clamp_max_attribute<epic_internal> := class<internal><computes>(attribute):
    ClampMax:string

clamp_max<epic_internal><constructor>(ClampMax:string)<computes> := clamp_max_attribute:
    ClampMax := ClampMax
