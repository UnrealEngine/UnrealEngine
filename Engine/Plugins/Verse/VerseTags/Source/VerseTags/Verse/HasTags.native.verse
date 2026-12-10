# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

# TODO: should this implement `diagnosable`? If so, how will that work together with the fact that `entity` is already implementing `diagnosable`?
@doc("An interface representing a queryable and mutable collection of tags.")
has_tags<public><native> := interface<epic_internal>(read_tags, write_tags){}
