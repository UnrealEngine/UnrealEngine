# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Assets }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

# Implemented by every reflected UAF shared-variables component
has_uaf_shared_variables<native><epic_internal> := interface<epic_internal>:

    # The UAF shared-variables asset this component was reflected from (each generated class overrides it via MakeAsset - see the reflector).
    InternalAsset<epic_internal>:animation_asset

    # Set a reflected variable by name. A digest-generated class can't author native C++, so this default delegates to the native routing free function below.
    SetProperty<epic_internal>(PropertyName:string, NewValue:any)<transacts>:void =
        RouteUAFSharedVariableSet(Self, InternalAsset, PropertyName, NewValue)

# Routes a shared-variable set to any UAF system running on the same entity as the component. Native because it walks the entity's mesh_component skeletal modifier stack - see HasUAFSharedVariables.cpp.
RouteUAFSharedVariableSet<epic_internal><native>(Component:has_uaf_shared_variables, Asset:animation_asset, PropertyName:string, NewValue:any)<transacts>:void
