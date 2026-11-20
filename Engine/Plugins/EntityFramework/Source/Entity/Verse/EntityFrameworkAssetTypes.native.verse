# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Assets }
using { /Verse.org/Native }

@doc("Reference type to editor defined prefab. Only generated digest code should reference this type.")
@predicts_compatible
entity_prefab<native><public> := class<computes><epic_internal>(asset) {}
