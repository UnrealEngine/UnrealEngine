# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_class @customattribhandler
asset_proxy_attribute<epic_internal> := class<internal><computes>(attribute):
    AssetProxy:string

asset_proxy<epic_internal><constructor>(AssetProxy:string)<computes> := asset_proxy_attribute:
    AssetProxy := AssetProxy