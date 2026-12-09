# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@experimental
damageable_component<epic_internal><native> := class<final_super>(component):

    @experimental
    Damage<public><native>(Amount:float):void

    @experimental
    DamagedEvent<public><native><final>:listenable(float) = subscribable_event_intrnl(float){}
