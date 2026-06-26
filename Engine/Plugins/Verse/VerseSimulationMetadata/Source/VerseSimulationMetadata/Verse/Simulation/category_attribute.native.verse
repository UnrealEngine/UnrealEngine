# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_class @attribscope_data @attribscope_function @customattribhandler
category_attribute<epic_internal> := class<internal><computes>(attribute):
    Category:string

category<epic_internal><constructor>(Category:string)<computes> := category_attribute:
    Category := Category
