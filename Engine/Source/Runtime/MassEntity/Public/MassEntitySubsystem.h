// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassSubsystemBase.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.generated.h"

#define UE_API MASSENTITY_API


/**
 * The sole responsibility of this world subsystem class is to host the default instance of FMassEntityManager
 * for a given UWorld. All the gameplay-related use cases of Mass (found in MassGameplay and related plugins)
 * use this by default.
 */
UCLASS(MinimalAPI)
class UMassEntitySubsystem : public UMassSubsystemBase
{
	GENERATED_BODY()

	//~USubsystem interface
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void PostInitialize() override;
	UE_API virtual void Deinitialize() override;
	//~End of USubsystem interface

	//~UWorldSubsystem interface
	UE_API virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
	//~End of UWorldSubsystem interface

public:
	UE_API UMassEntitySubsystem();

	//~UObject interface
	UE_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	//~End of UObject interface

	const FMassEntityManager& GetEntityManager() const
	{
		check(EntityManager);
		return *EntityManager.Get();
	}
	FMassEntityManager& GetMutableEntityManager()
	{
		check(EntityManager);
		return *EntityManager.Get();
	}

	struct UE_DEPRECATED(6.0, "The scope no longer creates the subsystem for any world type. "
		"In editor builds, editor preview worlds host the Mass core by world type (UMassSubsystemBase::DoesCoreSupportWorldType): remove the scope there.")
	FScopedAllowCreationForWorld : private FNoncopyable
	{
	};

protected:
	TSharedPtr<FMassEntityManager> EntityManager;
};

#undef UE_API
