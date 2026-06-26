# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_function @attribscope_data
validate_asset_path_attribute<epic_internal> := class<internal><computes>(attribute):
    Modifiers:string

validate_asset_path<epic_internal><constructor>(Modifiers:string)<computes> := validate_asset_path_attribute:
    Modifiers := Modifiers
