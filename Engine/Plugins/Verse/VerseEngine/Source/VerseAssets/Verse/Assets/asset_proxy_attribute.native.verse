# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_class @customattribhandler
asset_proxy_attribute<epic_internal> := class<internal><computes>(attribute):
    AssetProxy:string

asset_proxy<epic_internal><constructor>(AssetProxy:string)<computes> := asset_proxy_attribute:
    AssetProxy := AssetProxy