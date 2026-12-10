# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

subscribable_event<epic_internal>(t:type) := class(subscribable_event_intrnl(t)):
    Broadcast<epic_internal>(Val:t)<predicts>:void=
        Signal(Val)
