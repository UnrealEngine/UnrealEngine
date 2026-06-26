# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_class @attribscope_data @attribscope_function @customattribhandler
class_and_subclass_group_names_attribute<epic_internal> := class<internal><computes>(attribute):
    ClassGroupNames:string

# This attribute sets the class group category (i.e. affects the Class Picker) for both the target class and all its subclasses.
class_and_subclass_group_names<epic_internal><constructor>(ClassGroupNames:string)<computes> := class_and_subclass_group_names_attribute:
    ClassGroupNames := ClassGroupNames
