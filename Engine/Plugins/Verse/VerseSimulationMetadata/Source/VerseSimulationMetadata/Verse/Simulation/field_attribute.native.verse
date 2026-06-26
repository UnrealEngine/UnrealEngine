# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_class @attribscope_data @customattribhandler
field_attribute<epic_internal> := class<internal><computes>(attribute):
    FieldName:string

field<epic_internal><constructor>(FieldName:string)<computes> := field_attribute:
    FieldName := FieldName
