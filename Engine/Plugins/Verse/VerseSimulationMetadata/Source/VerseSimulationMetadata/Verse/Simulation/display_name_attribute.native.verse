# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_class @attribscope_data @attribscope_function @customattribhandler
display_name_attribute<epic_internal> := class<internal><computes>(attribute):
    DisplayName:string

display_name<epic_internal><constructor>(DisplayName:string)<computes> := display_name_attribute:
    DisplayName := DisplayName
