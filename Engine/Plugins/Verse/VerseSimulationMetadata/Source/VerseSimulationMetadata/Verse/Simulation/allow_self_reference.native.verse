# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

 # Temporary attribute until all self referencing code is supported in the engine
@attribscope_class @attribscope_data @customattribhandler
allow_self_reference<epic_internal> := class<computes>(attribute) {}
