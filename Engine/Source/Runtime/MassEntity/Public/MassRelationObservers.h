// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassObserverProcessor.h"
#include "MassEntityQuery.h"
#include "MassRelationObservers.generated.h"

namespace UE::Mass::Relations
{
	struct FRelationTypeTraits;
	enum class ERelationRole : uint8;
}

UCLASS()
class MASSENTITY_API UMassRelationObserver : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UMassRelationObserver();

	/**
	 * @return whether the configuration was successful. Failed observers won't get added to the observer manager and will get destroyed promptly.
	 */
	virtual bool ConfigureRelationObserver(UE::Mass::FTypeHandle InRegisteredTypeHandle, const UE::Mass::FRelationTypeTraits& Traits);

protected:
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;

	FMassEntityQuery EntityQuery;
	UE::Mass::FTypeHandle RelationTypeHandle;
	/** Relevant only when ObservedType is a fragment */
	EMassFragmentAccess ObservedTypeAccess = EMassFragmentAccess::ReadWrite;
	EMassFragmentAccess RelationFragmentAccessType = EMassFragmentAccess::ReadWrite;
	bool bAutoAddRelationFragment = true;

	FString DebugDescription;
};

UCLASS()
class MASSENTITY_API UMassRelationEntityCreation : public UMassRelationObserver
{
	GENERATED_BODY()
public:
	static constexpr int32 RelationCreationObserverExecutionPriority = 1024;

	UMassRelationEntityCreation();

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
};

/** Debug-time, detects relation elements being removed from the relation entities, which is not supposed to be done */
UCLASS()
class MASSENTITY_API UMassRelationEntityGuardDog : public UMassRelationObserver
{
	GENERATED_BODY()
public:
	UMassRelationEntityGuardDog();

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
};

/** cleans up data, removes enties in RoleMap if Entry.IsEmpty */
UCLASS()
class MASSENTITY_API UMassRelationEntityDestruction : public UMassRelationObserver
{
	GENERATED_BODY()
public:
	UMassRelationEntityDestruction();

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
};

UCLASS()
class MASSENTITY_API UMassRelationRoleDestruction : public UMassRelationObserver
{
	GENERATED_BODY()

public:
	UMassRelationRoleDestruction();

	virtual bool ConfigureRelationObserver(UE::Mass::FTypeHandle InRegisteredTypeHandle, const UE::Mass::FRelationTypeTraits& Traits) override;
	static void AddObserverInstances(FMassObserverManager& GetObserverManager, UE::Mass::FTypeHandle InRegisteredTypeHandle, const UE::Mass::FRelationTypeTraits& Traits);

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;

	FMassExecuteFunction ExecuteFunction;
	UE::Mass::Relations::ERelationRole RelationRole = UE::Mass::Relations::ERelationRole::MAX;
	const UScriptStruct* ExcludedRelationFragmentType = nullptr;
};
