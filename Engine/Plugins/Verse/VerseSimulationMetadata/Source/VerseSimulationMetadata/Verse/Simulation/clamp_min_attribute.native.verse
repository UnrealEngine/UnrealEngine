# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_data @customattribhandler
clamp_min_attribute<epic_internal> := class<internal><computes>(attribute):
    ClampMin:string

clamp_min<epic_internal><constructor>(ClampMin:string)<computes> := clamp_min_attribute:
    ClampMin := ClampMin
