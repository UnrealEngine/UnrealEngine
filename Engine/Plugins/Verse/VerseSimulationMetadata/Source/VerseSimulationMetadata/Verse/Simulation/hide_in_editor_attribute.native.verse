# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_class @customattribhandler
hide_in_editor<epic_internal> := class<computes>(attribute):
    # If specified and a cvar of this string exists and is set to true, use the other values here to dictate which class flags are applied
    CVar<epic_internal>:string = ""
    # If true CLASS_Hidden will be applied
    Hidden<epic_internal>:logic=true
    # If true CLASS_HideInDropDown will be applied
    HideInDropDown<epic_internal>:logic=true
