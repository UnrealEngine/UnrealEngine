# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_module @attribscope_class @attribscope_struct @attribscope_function @attribscope_data @attribscope_enum @attribscope_enumerator @attribscope_interface @attribscope_typedefinition
doc_attribute<epic_internal> := class<internal><computes>(attribute):
    DocumentationString:string

doc<epic_internal><constructor>(DocumentationString:string)<computes> := doc_attribute:
    DocumentationString := DocumentationString
