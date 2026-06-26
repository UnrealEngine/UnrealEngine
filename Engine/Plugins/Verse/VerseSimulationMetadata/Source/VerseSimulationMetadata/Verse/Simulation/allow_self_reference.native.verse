# Copyright Epic Games, Inc. All Rights Reserved.

 # Temporary attribute until all self referencing code is supported in the engine
@attribscope_class @attribscope_data @customattribhandler
allow_self_reference<epic_internal> := class<computes>(attribute) {}
