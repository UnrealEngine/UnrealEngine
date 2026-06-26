# Copyright Epic Games, Inc. All Rights Reserved.

subscribable_event<epic_internal>(t:type) := class(subscribable_event_intrnl(t)):
    Broadcast<epic_internal>(Val:t)<predicts>:void=
        Signal(Val)
