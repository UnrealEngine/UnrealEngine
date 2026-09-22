# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

# Scene event sent when the icon component changes
change_icon_component_event<epic_internal> := class(scene_event):
    Entity<public>:entity
    IconComponent<public>:?icon_component = false

@doc("Component that holds an icon for an entity.")
icon_component<public><native> := class<final_super>(component, has_icon):

    var Icon<override><getter(GetIcon)><setter(SetIcon)>:texture = external {}

    @editable
    @display_name("Icon")
    @replicated("RepNotify")
    var IconPrivate<private><native>:texture = texture {}
    OnRep_IconPrivate<private><native>():void
    var<private> HasChangedFields<epic_internal><native>:logic = false

    # Internal access by native code.
    GetIcon<private><native_callable>(:accessor):texture=
        IconPrivate

    SetIcon<private><native>(:accessor, InIcon:texture):void

    OnIconChanged<epic_internal><native_callable>():void=
        if (IsInitialized[]):
            Entity.SendDown(change_icon_component_event{ Entity := Entity, IconComponent := option{ Self } })

    OnBeginSimulation<override>():void=
        (super:)OnBeginSimulation()
        Entity.SendDown(change_icon_component_event{ Entity := Entity, IconComponent := option{ Self } })
        
    OnEndSimulation<override>():void=
        Entity.SendDown(change_icon_component_event{ Entity := Entity })
        (super:)OnEndSimulation()
