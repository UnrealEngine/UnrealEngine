# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

# TODO: Evaluate if this should have a public constructor such that it can be default constructed by creators.
@doc("A `tag_key` is the return value from adding a `tag` to a container implementing the `has_tags` interface, and is used to selectively remove such an instance from the same container.")
@import_as("/*.FVerseTagKey")
tag_key<public><native> := struct<internal><uht_comparable>{}
