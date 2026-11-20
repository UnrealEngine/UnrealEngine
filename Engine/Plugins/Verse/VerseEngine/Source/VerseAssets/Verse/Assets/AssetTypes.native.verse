# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/Restricted }
using { /Verse.org/Simulation }
using { /Verse.org/Colors }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

# Optional attribute which can be used by asset reflection code to annotate a particular entry with additional information
# This information is harvested when a compile error is cause by an individual piece of code and is combined hierarchically
# The purpose is to use this information to pinpoint exactly what asset an error came from and where in that asset
@attribscope_class @attribscope_struct @attribscope_data
asset_locus<epic_internal> := class<computes>(attribute):
    Whence<epic_internal>:string

@doc("Create an asset reference to the given internal asset path")
MakeAsset<native><epic_internal>(asset_type:subtype(asset), AssetPath:string)<converges>:asset_type

@doc("Create a texture asset reference with dimensions sourced at manifest-generation time")
MakeTextureAsset<native><epic_internal>(AssetPath:string, Width:float, Height:float)<converges>:texture

@import_as("/Script/VerseAssets.UVerseAssetPtr")
@ignore_constructor_access_specifier
asset_base<native> := class<computes><epic_internal>{}

@predicts_compatible
asset<native><epic_internal> := class<computes><epic_internal>(asset_base):

    GetAssetType<native><epic_internal>()<transacts><decides>:subtype(asset)

    InitializeNetworkReplication<native><epic_internal>()<transacts>:void

    SetPath<native><epic_internal>(InPath:string)<transacts>:void


@predicts_compatible
client_asset<native><epic_internal> := class<abstract><computes><epic_internal>(asset) {}

animation_asset<native><epic_internal> := interface<computes><epic_internal> {}

@predicts_compatible
animation_sequence<native><public> := class<computes><final><epic_internal>(asset, animation_asset) {}

material_like<native><epic_internal> := interface<epic_internal><computes>{}
@predicts_compatible
material<native><public> := class<epic_internal>(asset, property_changed_interface, material_like):
    @transient
    MaterialPath<epic_internal><native>:string = ""	

    OnPropertyChangedFromVerse<native><override>(PropertyName:string)<transacts>:void

    SetFloatProperty<native><epic_internal>(PropertyName:string, NewFloat:float)<transacts>:void

    SetColorProperty<native><epic_internal>(PropertyName:string, NewColor:color)<transacts>:void

    # Keeps the parameter's current alpha: generated setters call it for content uploaded at 44.00 or later.
    SetColorPropertyPreservingAlpha<native><epic_internal>(PropertyName:string, NewColor:color)<transacts>:void

    SetTextureProperty<native><epic_internal>(PropertyName:string, NewTexture:texture)<transacts>:void

    block:
        InitializeNetworkReplication()
        if(MaterialPath.Length > 0):
            SetPath(MaterialPath)

@available{MinUploadedAtFNVersion := 4100}
@predicts_compatible
control_rig<native><epic_internal> := class<final><epic_internal>(asset, animation_asset) {}

@available{MinUploadedAtFNVersion := 4100}
@predicts_compatible
control_rig_blueprint<native><epic_internal> := class<final><epic_internal>(asset, animation_asset) {}

@available{MinUploadedAtFNVersion := 4220}
@predicts_compatible
uaf_system<native><epic_internal> := class<final><epic_internal>(asset, animation_asset) {}

@available{MinUploadedAtFNVersion := 4240}
@predicts_compatible
uaf_shared_variables<native><epic_internal> := class<epic_internal>(asset, animation_asset) {}

@predicts_compatible
particle_system<native><public> := class<computes><final><epic_internal>(client_asset) {}

@predicts_compatible
particle_data_channel<native><epic_internal> := class<computes><epic_internal>(client_asset) { }

@predicts_compatible
skeletal_mesh<native><epic_internal> := class<computes><final><epic_internal>(mesh) {}

@predicts_compatible
landscape_mesh<native><epic_internal> := class<computes><final><epic_internal>(mesh) {}

@predicts_compatible
mesh<native><public> := class<computes><epic_internal>(asset) {}

# todo: deprecate
@predicts_compatible
sound<native><epic_internal> := class<computes><final><epic_internal>(client_asset) {}

@predicts_compatible
sound_wave<native><public> := class<epic_internal><computes><final>(client_asset) {}

@predicts_compatible
metasound<native><epic_internal> := class<epic_internal><computes><final>(client_asset) {}

@predicts_compatible
font<native><epic_internal> := class<computes><final><epic_internal>(client_asset) {}


@predicts_compatible
level<native><epic_internal> := class<computes><final><epic_internal>(asset) {}

image_dimensions<native><epic_internal> := interface<computes>:
    Height<epic_internal>:float
    Width<epic_internal>:float

@predicts_compatible
texture_base<native><epic_internal> := class<computes><epic_internal>(asset) {}
@predicts_compatible
texture<native><public> := class<computes><final><epic_internal>(texture_base, material_like, image_dimensions):
    @validator_ignore_access_specifiers
    Height<native><override>:float = 0.0
    @validator_ignore_access_specifiers
    Width<native><override>:float = 0.0

input_action<native><public>(t:type) := class<epic_internal><allocates><unique><computes>(asset):
    @validator_ignore_access_specifiers
    Path<native><epic_internal>:string = ""
    RequiredByCompiler<epic_internal>:?t = false

    OnInputActionConstructed<private><native>()<computes>:void
    block:
        OnInputActionConstructed()

@predicts_compatible
input_mapping<native><public> := class<epic_internal><computes>(asset) {}

@predicts_compatible
camera_rig_asset<native><epic_internal> := class<computes><epic_internal>(asset) {}

#This is a Coro hack (not entirely a "hack" but not something we should ever ship in its current form) do not remove <epic_internal> EVER unless otherwise told.
@predicts_compatible
network_physics_settings_data<native><epic_internal> := class<computes><epic_internal>(asset){}
