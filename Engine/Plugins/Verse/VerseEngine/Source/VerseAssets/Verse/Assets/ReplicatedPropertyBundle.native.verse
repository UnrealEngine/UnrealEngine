# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@import_as("/Script/VerseAssets.UVerseRootReplicatedObject")
verse_root_replicated_object<native> := class<computes><epic_internal>{}

replicated_property_bundle<native><epic_internal> := class(verse_root_replicated_object, property_changed_interface):
    OnPropertyChangedFromVerse<native><override>(PropertyName:string)<transacts>:void

@predicts_compatible
material_with_property_bundle<native><epic_internal> := class(material):
    LinkSharedPropertyBundles<native><epic_internal>()<transacts>:void
