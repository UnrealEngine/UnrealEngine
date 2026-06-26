# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Simulation/Tags }

# Internal helper component for the tag query system
@hide_in_editor
tag_query_manager_component<native><internal> := class<final_super><final>(component):

	# component interface
	OnUninitializingInternal<native><override>():void
