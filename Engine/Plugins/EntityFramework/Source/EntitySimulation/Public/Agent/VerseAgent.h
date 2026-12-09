// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Entity.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Localization/VerseLocalizableValue.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "VersePersistentVarWeakMapKey.h"

#include "Simulation.agent.gen.h"
#include "Simulation.localizable_agent.gen.h"
#include "Simulation.user.gen.h"

#define UE_API ENTITYSIMULATION_API

class AController;
struct FUniqueNetIdRepl;

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogAgent, Warning, All);

namespace verse {

struct locale;

class agent : public verse::entity
{
	AGENT_DEF();

public:

	static UE_API agent* GetAgentForController(const UWorld* World, AController* InController);
	static UE_API agent* GetAgentForNetId(const UWorld* World, const FUniqueNetIdRepl& UniqueId);

	UE_API AController* GetController() const;
	UE_API void SetController(AController* InController);

	/** Marks an engine-created agent so its entity restrictions do not depend on controller lifetime. */
	UE_API void MarkAsEngineManaged();

	UE_API virtual void RemoveFromParent() override;
	UE_API virtual void AddEntities(TArray<TNonNullPtr<entity>> const& NewChildEntities) override;
	UE_API virtual void AddEntities(TArray<TNonNullPtr<verse::entity>> const& NewChildEntities, Einternal_access_specifier Specifier) override;
	UE_API virtual void AddComponents(TArray<TNonNullPtr<component>> const& NewComponents) override;
	UE_API virtual void AddComponents(TArray<TNonNullPtr<verse::component>> const& NewComponents, Einternal_access_specifier Specifier) override;
	UE_API virtual void RemoveComponents(TArray<TNonNullPtr<component>> const& ComponentsToRemove) override;

	/** Returns this agent's NetId. Reads from User on the server; falls back to the replicated UniqueNetId on clients. */
	UE_API const FUniqueNetIdRepl& GetNetId() const;

	UE_API void SetUser(TNonNullPtr<verse::user> InUser, const FUniqueNetIdRepl& InUniqueNetId);

protected:
	UE_API virtual bool IsValidParent(TNonNullPtr<verse::entity> Entity) const override;

	bool IsRestrictedEntity() const;
	virtual void AddedToScene(TNotNull<UWorld*> InWorld) override;

private: 

	UE_API void OnRep_ReplicatedUniqueNetId();
	void OnWorldOrNetIdChanged();

	UPROPERTY()
	TWeakObjectPtr<AController> Controller;

	bool bIsEngineManaged = false;

	/** The unique User that governs this agent. Should be assigned at creation of agent. */
	TVal<TOptional<TNonNullPtr<verse::user>>> User{ NullOpt };
	TVal<FUniqueNetIdRepl> ReplicatedUniqueNetId;
};

class localizable_agent : public localizable_value
{
	LOCALIZABLE_AGENT_DEF()

public:

	TVal<TNonNullPtr<agent>> Value{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

class user : public UObject
{
	USER_DEF()

public:
	UE_API void Initialize(const FUniqueNetIdRepl& UniqueId);
	UE_API const FUniqueNetIdRepl& GetNetId() const;

private:
	UPROPERTY(Transient)
	FUniqueNetIdRepl UniqueNetId;
};

}

#undef UE_API
