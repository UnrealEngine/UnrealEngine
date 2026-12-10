# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_data @customattribhandler
ui_max_attribute<epic_internal> := class<internal><computes>(attribute):
    UIMax:string

ui_max<epic_internal><constructor>(UIMax:string)<computes> := ui_max_attribute:
    UIMax := UIMax
