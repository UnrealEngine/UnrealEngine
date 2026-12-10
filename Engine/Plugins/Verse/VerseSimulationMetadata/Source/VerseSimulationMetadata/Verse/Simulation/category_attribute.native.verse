# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_class @attribscope_data @attribscope_function @customattribhandler
category_attribute<epic_internal> := class<internal><computes>(attribute):
    Category:string

category<epic_internal><constructor>(Category:string)<computes> := category_attribute:
    Category := Category
