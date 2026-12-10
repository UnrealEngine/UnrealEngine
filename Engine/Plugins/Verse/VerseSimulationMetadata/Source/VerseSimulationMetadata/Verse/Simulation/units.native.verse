# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_data @customattribhandler
units_attribute<epic_internal> := class<internal><computes>(attribute):
    Unit:string

units<epic_internal><constructor>(Unit:string)<computes> := units_attribute:
    Unit := Unit

