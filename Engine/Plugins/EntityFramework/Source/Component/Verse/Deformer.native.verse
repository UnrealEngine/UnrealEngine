# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Base class for all deformers.")
deformer<epic_internal><native> := class<abstract>(enableable){}

# NOTE: 
# The proposal declares `has_deformer` as `interface(has_dynamic_fields)`, with the order of the dynamic fields defining the deformer execution order.
# `has_dynamic_fields` does not exist yet (Verse dynamic fields are specified but not implemented),
# so the parent interface is omitted here.

@doc("Defines if the mesh has deformer capabilities.\n{
     }This can be physics deformers, ML ones or standard animation ones.")
@experimental
has_deformer<epic_internal> := interface:

    @doc("Get the list of deformers affecting the implementor of the interface.")
    GetDeformers<epic_internal>():[]deformer

    @doc("Get the list of owned deformers.")
    GetOwnedDeformers<epic_internal>():[]deformer

