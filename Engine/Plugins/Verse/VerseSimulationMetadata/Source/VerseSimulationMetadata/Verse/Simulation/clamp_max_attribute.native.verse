# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_data @customattribhandler
clamp_max_attribute<epic_internal> := class<internal><computes>(attribute):
    ClampMax:string

clamp_max<epic_internal><constructor>(ClampMax:string)<computes> := clamp_max_attribute:
    ClampMax := ClampMax
