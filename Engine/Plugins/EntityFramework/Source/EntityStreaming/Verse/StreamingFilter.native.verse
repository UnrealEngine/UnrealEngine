# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

# A streaming filter decides, whatever the distance, whether the streaming cells of the entities that name it are
# wanted. An entity names a filter in its streaming_component, and is also filtered by the filters of the entities
# above it. A filter is only an identity: its class, which is never instantiated by entity streaming.
# What a filter means, and its state, is the business of whoever defines it and sets its state.
streaming_filter<native><epic_internal> := class<abstract><computes>{}
