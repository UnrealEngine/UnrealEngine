# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Native }

@doc("Reference type to editor defined prefab. Only generated digest code should reference this type.")
@predicts_compatible
entity_prefab<native><public> := class<computes><epic_internal>(asset) {}
