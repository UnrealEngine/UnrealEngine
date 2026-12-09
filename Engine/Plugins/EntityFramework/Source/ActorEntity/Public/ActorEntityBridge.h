// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SubclassOf.h"
#include "Templates/UnrealTypeTraits.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace verse
{
	class component;
	class entity;
}

class UActorEntityComponent;

class FActorEntityBridge : public TSharedFromThis<FActorEntityBridge>
{

public:
	virtual ~FActorEntityBridge() = default;

	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) {}
	virtual void Bind() {}
	virtual void UnBind() {}

	TWeakObjectPtr<const UObject> Owner;
	TWeakObjectPtr<UActorEntityComponent> ActorEntityComponent;

	/** Name of the entity component class this bridge maps to. Used as the profiling scope name for Bind. */
	FName BridgeName;

protected:

#ifndef BRIDGE_GUARD
	#define BRIDGE_GUARD(GuardName) if(BridgeGuards.Contains(GuardName)){return;} FScopedBridgeGuard ScopedGuard = FScopedBridgeGuard(this, GuardName);
#endif

	TSet<FName> BridgeGuards;
	struct FScopedBridgeGuard
	{
		FScopedBridgeGuard(FActorEntityBridge* InBridge, FName InName)
		{
			Bridge = InBridge;
			Name = InName;

			Bridge->BridgeGuards.Add(Name);
		}

		~FScopedBridgeGuard()
		{
			Bridge->BridgeGuards.Remove(Name);
		}

	private:
		FActorEntityBridge* Bridge = nullptr;
		FName Name;
	};
};


template <typename EntityComponentType
	UE_REQUIRES(std::is_base_of_v<verse::component, EntityComponentType>)>
class TActorEntityBridge : public FActorEntityBridge
{
public:
	static TSubclassOf<verse::component> GetEntityComponentType() { return EntityComponentType::StaticClass(); }
};
