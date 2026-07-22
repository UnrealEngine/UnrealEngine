# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/Presentation }
using { /Verse.org/Simulation }

EmptyMessage<epic_internal><localizes>:message = ""

@doc("Verse identity for an item definition")
@experimental
verse_cosmetic_item_definition<native><epic_internal> := class<concrete>(has_icon, has_description):
    TemplateID<epic_internal><native>:string = ""
    PrimaryAssetId<epic_internal><native>:string = ""
    var Icon<override>:texture = texture{}
    var Name<override>:message = EmptyMessage
    var Description<override>:message = EmptyMessage
    var ShortDescription<override>:message = EmptyMessage

@doc("Verse identity for a variant token")
@experimental
verse_cosmetic_variant_token_item_definition<native><epic_internal> := class<concrete>(verse_cosmetic_item_definition):
    ItemDefinition<epic_internal><native>:?verse_cosmetic_item_definition = false