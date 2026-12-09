# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org }
using { /Verse.org/Native }
using { /Verse.org/Colors }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

# Scene event sent when the rarity component changes
@available{MinUploadedAtFNVersion := 4000} # rarity introduced at this version
change_rarity_component_event<epic_internal> := class(scene_event):
    Entity<public>:entity
    RarityComponent<public>:?rarity_component = false

@doc("Component that denotes the rarity of an entity.")
@available{MinUploadedAtFNVersion := 4000} # rarity introduced at this version
rarity_component<public><native> := class<final_super>(component):

    @doc("The rarity of this entity. An entity can have only one rarity.")
    var Rarity<public><getter(GetRarity)><setter(SetRarity)>:rarity = external{}
    
    @editable{EditorIgnoreAccessSpecifiers := true}
    @display_name("Rarity")
    var RarityPrivate<private><native>:rarity = rarity{}
    @validator_ignore_access_specifiers
    var<private> HasChangedFields<epic_internal><native>:logic = false
    
    @replicated("RepNotify")
    @validator_ignore_access_specifiers
    var RarityValue<private><native>:int = -1
    OnRep_RarityValue<private><native>():void

    @replicated("RepNotify")
    @validator_ignore_access_specifiers
    var RarityColor<private><native>:color = color{}
    OnRep_RarityColor<private><native>():void

    @replicated("RepNotify")
    @validator_ignore_access_specifiers
    var IsCustomRarity<private><native>:logic = false
    OnRep_IsCustomRarity<private><native>():void

    GetRarity<native><epic_internal>(:accessor)<transacts> : rarity
    SetRarity<native><epic_internal>(:accessor, InRarity:rarity)<transacts> : void

    OnBeginSimulation<override>():void=
        (super:)OnBeginSimulation()
        Entity.SendDown(change_rarity_component_event{ Entity := Entity, RarityComponent := option{ Self } })
        
    OnEndSimulation<override>():void=
        Entity.SendDown(change_rarity_component_event{ Entity := Entity })
        (super:)OnEndSimulation()
