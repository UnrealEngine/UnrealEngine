# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_data @customattribhandler
ui_max_attribute<epic_internal> := class<internal><computes>(attribute):
    UIMax:string

ui_max<epic_internal><constructor>(UIMax:string)<computes> := ui_max_attribute:
    UIMax := UIMax
