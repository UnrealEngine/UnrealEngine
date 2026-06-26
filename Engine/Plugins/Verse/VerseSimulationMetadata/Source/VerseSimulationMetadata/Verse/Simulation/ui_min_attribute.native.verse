# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_data @customattribhandler
ui_min_attribute<epic_internal> := class<internal><computes>(attribute):
    UIMin:string

ui_min<epic_internal><constructor>(UIMin:string)<computes> := ui_min_attribute:
    UIMin := UIMin
