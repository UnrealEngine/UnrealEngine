# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }

replication_component<native><epic_internal> := class<final_super>(component):

    # Internal lifetime overrides
    OnAddedToSceneInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void
    OnBeginSimulationInternal<native><override>():void
    OnEndSimulationInternal<native><override>():void
    
    @doc("Internal only - Flag to enable or disable replication")
	@category("Epic Internal")
    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    EnableReplication<epic_internal><native>:logic = true

    @doc("Internal only - Flag to make this entity always relevant for replication to clients")
	@category("Epic Internal")
    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    AlwaysRelevant<epic_internal><native>:logic = false

	var NetCullDistance<epic_internal><getter(GetNetCullDistance)><setter(SetNetCullDistance)>:float = external{}
	GetNetCullDistance<private>(Accessor:accessor)<transacts>:float = NetCullDistanceInternal
    SetNetCullDistance<private><native>(Accessor:accessor, NewValue:float)<transacts>:void

	@doc("Internal only - The distance at which an entity with a transform_component will no longer be relevant")
	@category("Epic Internal")
	@display_name("NetCullDistance")
	@editable{EditorIgnoreAccessSpecifiers := true}
    var NetCullDistanceInternal<private><native>:float = 15000.0

	SetNetCullDistanceOverride<epic_internal><native>(Override:float)<transacts>:void
	ClearNetCullDistanceOverride<epic_internal><native>()<transacts>:void
