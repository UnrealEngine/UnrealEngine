# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@hide_in_editor
test_replication_component<native><epic_internal> := class<final_super>(component):

    @replicated("RepNotify")
    var VarFloat<native>:float = 0.0

    OnRep_VarFloat<native>():void

    # Replicated with a RepNotify that takes the previous value, the way transform_component's local transform is.
    @replicated("RepNotify")
    var VarTransform<native>:transform = transform{}

    OnRep_VarTransform<native>(PreviousVarTransform:transform):void

    @replicated("")
    var<private> TestReplicatedSubObject<native><epic_internal>:?test_replication_object = false


@hide_in_editor
test_replication_object<native><epic_internal> := class:

    @replicated("RepNotify")
    var VarFloat<native>:float = 0.0

    OnRep_VarFloat<native>():void


@hide_in_editor
test_component_dependency_init<native><epic_internal> := class<final_super>(component):

	@replicated("")
	var Integer<native>:int = 0

	@replicated("")
	var AutoComponent<native><epic_internal>:?component = false


@hide_in_editor
test_component_dependency_auto<native><epic_internal>:= class<final_super>(component):

	@replicated("")
    var Integer<native>:int = 0

@hide_in_editor
test_component_replication_settings<native><epic_internal> := class<final_super>(component) {}

@hide_in_editor
test_not_replicated_component<native><epic_internal> := class<final_super>(component) {}
	

@hide_in_editor
test_stable_entity<native><epic_internal> := class<concrete><unique><transacts>(entity){}

@hide_in_editor
test_scene_counter_component<native><epic_internal> := class<final_super>(component) {}

@hide_in_editor
test_base_replicated_component<native><epic_internal> := class<final_super>(component):
	@replicated("")
	var ReplicatedInt<native>:int = 0

@hide_in_editor
test_dynamic_component<native><epic_internal> := class<final_super>(test_base_replicated_component) {}

@hide_in_editor
test_stable_component<native><epic_internal> := class<final_super>(test_base_replicated_component):

    @replicated("RepNotify")
    var VarInt<native>:int = 0
	OnRep_VarInt<native>():void

	@replicated("")
	var bForceDynamic<native>:logic = false

@hide_in_editor
test_netculldistance<native><epic_internal> := class<final_super>(component):

	OnSimulate<override>()<suspends>:void =

		NewCullDistance:float = 100.0

		if (RepComponent := Entity.GetComponent[replication_component]):
			set RepComponent.NetCullDistance = NewCullDistance;
			Print("Step1: Culldistance set to 100.0")
			Sleep(0.25)
			RepComponent.SetNetCullDistanceOverride(2000.0)
			Print("Step2: Override set to 2000")
			Sleep(0.25)
			RepComponent.ClearNetCullDistanceOverride()
			Print("Step3: Override cleared")
			Sleep(0.25)
			set RepComponent.NetCullDistance = 1500.0
			Print("Step4: Culldistance set to 1500")

@hide_in_editor
test_component_never_replicate_condition<native><epic_internal> := class<final_super>(component) {}

@hide_in_editor
test_component_netgroup_condition<native><epic_internal> := class<final_super>(component) {}

@hide_in_editor
test_entity_creationorder<native><epic_internal> := class<final_super>(entity):

@hide_in_editor
test_stable_subobject<native><epic_internal> := class:

	@replicated("")
	var VarInt<native>:int = 0

@hide_in_editor
test_subobject_with_subobject<native><epic_internal> := class:
	
	@replicated("")
	var VarInt<native>:int = 0
		
@hide_in_editor
test_component_creationorder_first<native><epic_internal> := class<final_super>(component) {}

@hide_in_editor
test_component_creationorder_second<native><epic_internal> := class<final_super>(component) {}

@hide_in_editor
test_component_creationorder_third<native><epic_internal> := class<final_super>(component) {}

@hide_in_editor
test_component_creationorder_embedded<native><epic_internal> := class<final_super>(component) {}

@hide_in_editor
test_entity_with_variables<native><epic_internal> := class<final_super>(entity):
	@replicated("RepNotify")
    var VarInt<native>:int = 0
	OnRep_VarInt<native>():void

# Class used as a subobject that simply holds a replicated value
@hide_in_editor
test_subobject_value<native><epic_internal> := class:
	@replicated("RepNotify")
	var VarInt<native>:int = 0
	OnRep_VarInt<native>():void

# Derived class that overrides the replicated value
@hide_in_editor
test_subobject_value_derived<native><epic_internal> := class<final_super>(test_subobject_value):
	var VarInt<override>:int = 200

# Base component owning an optional replicated subobject
@hide_in_editor
test_subobject_base_component<native><epic_internal> := class<final_super>(component):
	# <public> so it can be set directly in a construction archetype, e.g.
	#   test_subobject_base_component{ Entity := E, SubObjectInternal := option{ test_subobject_value{ VarInt := 222 } } }
	@replicated("")
	var<public> SubObjectInternal<native><epic_internal>:?test_subobject_value = false

	# Native setter used by the runtime-construction form: registers the subobject for replication.
	AssignSubObject<native><epic_internal>(NewValue:test_subobject_value):void

# Derived component that allocates a test_subobject_value_derived subobject in native
@hide_in_editor
test_subobject_base_component_derived<native><epic_internal> := class<final_super>(test_subobject_base_component) {}

# Derived component that overrides the optional subobject
@hide_in_editor
test_subobject_override_component<native><epic_internal> := class<final_super>(test_subobject_base_component):
	var SubObjectInternal<override>:?test_subobject_value = option{ test_subobject_value{ VarInt := 777 } }

# Derived component that overrides via a setter
@hide_in_editor
test_subobject_runtime_component<native><epic_internal> := class<final_super>(test_subobject_base_component):
	OnBeginSimulation<override>():void =
		(super:)OnBeginSimulation()
		AssignSubObject(test_subobject_value{ VarInt := 888 })

# Owner component that assigns its subobject inside a function (OnBeginSimulation) rather than at
# the class level, mirroring the commented IntComp flow in StaticInteractable.verse.
@hide_in_editor
test_subobject_infunction_component<native><epic_internal> := class<final_super>(test_subobject_base_component):
	OnBeginSimulation<override>():void =
		(super:)OnBeginSimulation()
		AssignSubObject(test_subobject_value{ VarInt := 1111 })

# ----------------------------------------------------------------------------
# Component reentrancy during replication dispatch (GetOrCreateComponent).
# A "creator" component calls GetOrCreateComponent for a "follower" type from a
# lifecycle callback that also runs on the client during Iris dispatch. When the
# creator attaches during the entity scene-attach (a class-default component) and
# the follower is a dynamic sibling replicated in the same batch, the client
# creates a local follower before Iris attaches the replicated one.
# ----------------------------------------------------------------------------

# Dynamic replicated component used as the reentrantly-created target.
@hide_in_editor
test_reentrant_follower<native><epic_internal> := class<final_super>(component):

	@replicated("RepNotify")
	var Payload<native>:int = 0
	OnRep_Payload<native>():void

# Component whose class defaults reference a plugin asset, so the client
# defers its attach through the preload path (replication_component::PreloadComponentsAssets).
@hide_in_editor
test_component_asset_anim<native><epic_internal> := class<final_super>(component):

	PreloadedAsset:asset = MakeAsset(asset, "/EntityFrameworkTests/AnimationTest/TestAnimation.TestAnimation")

	@replicated("RepNotify")
	var Payload<native>:int = 0
	OnRep_Payload<native>():void

# Component that reentrantly calls GetOrCreateComponent from a client lifecycle
# callback. The phase and target type are driven by native static config.
@hide_in_editor
test_reentrant_creator<native><epic_internal> := class<final_super>(component):

	@replicated("RepNotify")
	var TriggerValue<native>:int = 0
	OnRep_TriggerValue<native>():void

	@replicated("")
	var DelayedRef<native><epic_internal>:?entity = false

# Entity owning a class-default creator so the creator attaches during the entity
# scene-attach, before dynamic sibling components are attached.
@hide_in_editor
test_reentrant_entity<native><epic_internal> := class<concrete>(entity):

	@field("Components")
	Creator<native>:test_reentrant_creator = test_reentrant_creator{ Entity:=GetSelfEntityForComponentInitialization() }