# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_data @customattribhandler
ui_min_attribute<epic_internal> := class<internal><computes>(attribute):
    UIMin:string

ui_min<epic_internal><constructor>(UIMin:string)<computes> := ui_min_attribute:
    UIMin := UIMin
