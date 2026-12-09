// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/NotNull.h"
#include "UObject/CoreNetTypes.h"


namespace verse
{
	class component;
	class entity;
};

namespace UE::Net
{

class FSceneGraphNetAPI
{

private:
	FSceneGraphNetAPI() = delete;
	~FSceneGraphNetAPI() = delete;

public:

	/**
	 * ---------------- About subobjects ---------------------
	 * 
	 * Adding replicated subobjects via their parent is important.
	 * The parent-child relationship determines replication order which garanties that the parent will be instantiated on the client before it's children.
	 * So an ownership chain that looks like this:
	 * Entity
	 *    |---> SubObjectA
	 *    |---> ComponentZ
	 *                 |---> SubObjectB
	 *                              |---> SubObjectC
	 * 
	 * Needs to be registered in this order on the server:
	 * FSceneGraphNetAPI::AddReplicatedSubObject(Entity, SubObjectA)
	 * (ComponentZ registration is done by the framework)
	 * FSceneGraphNetAPI::AddReplicatedSubObject(ComponentZ, SubObjectB)
	 * FSceneGraphNetAPI::AddReplicatedSubObject(ComponentZ, SubObjectC)
	 * 
	 * Parenting can only be done on an entity or component at the moment but will be extended later.
	 * Also a subobject can only have a single parent at the moment. This feature might also be added later if requested.
	 */

	/** 
	 * Register a replicated subobject parented to the entity.
	 * 
	 * The subobject will be replicated along with the entity while it is in simulating state.
	 * It's important to note that this adds a GC reference to the object.
	 * If the object needs to be destroyed, you MUST remove it manually via RemoveReplicatedSubObject.

	 * @param NetCondition 	The condition that can be used to control to whom this subobject is replicated to. Default is none which means all clients receive it.
	 * @return Returns true if the subobject was added to the list. Returns false if it failed to be added or if the subobject was already in the list.
	 */
	ENTITY_API static bool AddReplicatedSubObject(TNotNull<verse::entity*> InParentEntity, TNotNull<UObject*> InSubObject, ELifetimeCondition NetCondition = COND_None);

	/** 
	 * Remove a replicated subobject parented to the entity
	 * When the entity is in simulation state the subobject will stop replicating immediately.
	 */
	ENTITY_API static void RemoveReplicatedSubObject(TNotNull<verse::entity*> InParentEntity, TNotNull<UObject*> InSubObject);

	/** 
	 * Add a replicated subobject parented to a component. 
	 * 
	 * The subobject will be replicated when the component is in simulating state and stop replicating when the component ends simulation.
	 * It's important to note that this adds a GC reference to the object.
	 * If the object needs to be destroyed independently of the component, you MUST remove it manually via RemoveReplicatedSubObject.
	 * Otherwise the references to this component's replicated subobjects will get automatically cleared when the component gets uninitialized.
	 * 
	 * @param NetCondition 	The condition that can be used to control to whom this subobject is replicated to. Default is none which means all clients receive it.
	 * @return Returns true if the subobject was added to the list. Returns false if it failed to be added or if the subobject was already in the list.
	 */
	ENTITY_API static bool AddReplicatedSubObject(TNotNull<verse::component*> InParentComponent, TNotNull<UObject*> InSubObject, ELifetimeCondition NetCondition = COND_None);

	/** 
	 * Remove a replicated subobject parented to this component.
	 * If the component is in simulation state the subobject will stop replicating immediately.
	 */
	ENTITY_API static void RemoveReplicatedSubObject(TNotNull<verse::component*> InParentComponent, TNotNull<UObject*> InSubObject);

};

} // end namespace UE::Net