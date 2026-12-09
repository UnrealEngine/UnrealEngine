# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@hide_in_editor
test_contentscope_events_component<native><epic_internal> := class<final_super>(component):
    
    var KeyframedEvent<native>:?cancelable = false
    KeyframeReachedEvent<native><public>:listenable()=subscribable_event_intrnl(){}
    var Complete:logic = false

    OnBeginSimulation<override>():void=
        (super:)OnBeginSimulation()
        set KeyframedEvent = option { KeyframeReachedEvent.Subscribe(OnMovementComplete) }
        
    OnMovementComplete():void=
        set Complete = true;

@hide_in_editor
test_contentscope_execution_component<native><epic_internal> := class<final_super>(component):

    var PrePhysEvent<native>:?cancelable = false
    var Complete:logic = false
    
    OnBeginSimulation<override>():void=
        (super:)OnBeginSimulation()
        set PrePhysEvent = option { TickEvents.PrePhysics.Subscribe(OnPhysicsTick) }
        
    OnPhysicsTick(Derp:float):void=
        set Complete = true;
