# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_class @attribscope_data @attribscope_function @customattribhandler
tool_tip_attribute<epic_internal> := class<internal><computes>(attribute):
    ToolTip:string

tool_tip<epic_internal><constructor>(ToolTip:string)<computes> := tool_tip_attribute:
    ToolTip := ToolTip
