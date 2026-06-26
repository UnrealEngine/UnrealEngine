# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_class @attribscope_data @attribscope_function @customattribhandler
tool_tip_attribute<epic_internal> := class<internal><computes>(attribute):
    ToolTip:string

tool_tip<epic_internal><constructor>(ToolTip:string)<computes> := tool_tip_attribute:
    ToolTip := ToolTip
