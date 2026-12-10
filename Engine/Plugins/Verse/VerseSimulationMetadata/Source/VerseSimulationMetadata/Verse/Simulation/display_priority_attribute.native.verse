# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_class @attribscope_data @attribscope_function @customattribhandler
display_priority_attribute<epic_internal> := class<internal><computes>(attribute):
    DisplayPriority:string

display_priority<epic_internal><constructor>(DisplayPriority:string)<computes> := display_priority_attribute:
    DisplayPriority := DisplayPriority
