// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Subsystems/WorldSubsystem.h"
#include "Mass/TypeManager.h"
#include "MassSystem.h"
#include "Subsystems/SubsystemCollection.h"
#include "MassCoreConcepts.h"

#include <type_traits>

#include "MassSubsystemBase.generated.h"

#define UE_API MASSENTITY_API

struct FMassEntityManager;

namespace UE::Mass
{
	namespace Subsystems
	{
		struct FInitializationState
		{
			uint8 bInitializeCalled : 1 = false;
			uint8 bPostInitializeCalled : 1 = false;
			uint8 bOnWorldBeginPlayCalled : 1 = false;
		};

		UE_API void RegisterSubsystemType(FSubsystemCollectionBase& Collection, TSubclassOf<USubsystem> SubsystemClass, FSystemTypeTraits&& Traits);
		UE_API void RegisterSubsystemType(TSharedRef<FMassEntityManager> EntityManager, TSubclassOf<USubsystem> SubsystemClass, FSystemTypeTraits&& Traits);
		UE_API void RegisterSubsystemType(FSubsystemCollectionBase& Collection, TSubclassOf<USubsystem> SubsystemClass);
	} // namespace Subsystems
} // namespace UE::Mass

/**
 * The sole responsibility of this world subsystem class is to serve functionality common to all
 * Mass-related UWorldSubsystem-based subsystems, like whether the subsystems should get created at all.
 */
UCLASS(Abstract, config = Mass, defaultconfig, MinimalAPI)
class UMassSubsystemBase : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	static UE_API bool AreRuntimeMassSubsystemsAllowed(UObject* Outer);

	/**
	 * Whether worlds of the given type host the Mass core: the entity manager, the signals and the end-of-frame presentation.
	 * Those are the default world subsystem types plus, in editor builds, the editor preview worlds.
	 * Content presented through Mass has to render there too (an asset editor viewport, a thumbnail).
	 * A game preview world is left out, and so is an editor preview world outside the editor.
	 * The other Mass subsystems keep the default types.
	 */
	static UE_API bool DoesCoreSupportWorldType(EWorldType::Type WorldType);

	UE::Mass::Subsystems::FInitializationState GetInitializationState() const
	{
		return InitializationState;
	}

protected:
	//~USubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void PostInitialize() override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	//~End of USubsystem interface

	/**
	 * Needs to be called in Initialize for subsystems we want to behave properly when dynamically added after UWorld::BeginPlay
	 * (for example via GameplayFeatureActions). This is required for subsystems relying on their PostInitialize and/or OnWorldBeginPlay called.
	 */
	UE_API void HandleLateCreation();

	/**
	 * Registers given subsystem class as part of Mass type information. Needs to be called as part of Initialize override.
	 * Note that calling the function is only required if the registered traits differ from the parent class'.
	 * T can be the USubsystem-derived class itself or its FMassSystem wrapper struct.
	 */
	template <UE::Mass::CSystem T>
	void OverrideSubsystemTraits(FSubsystemCollectionBase& Collection)
	{
		if constexpr (std::is_base_of_v<FMassSystem, UE::Mass::Clean<T>>)
		{
			static_assert(requires { typename TMassSystemTraits<UE::Mass::Clean<T>>::FSubsystemClass; }
				, "The given FMassSystem type is not associated with a subsystem class. Declare the association with UE_DECLARE_MASS_SUBSYSTEM_WRAPPER. See MassSystem.h.");
			using FSubsystemClass = typename TMassSystemTraits<UE::Mass::Clean<T>>::FSubsystemClass;
			UE::Mass::Subsystems::RegisterSubsystemType(Collection, FSubsystemClass::StaticClass(), UE::Mass::FSystemTypeTraits::Make<FSubsystemClass>());
		}
		else
		{
			UE::Mass::Subsystems::RegisterSubsystemType(Collection, T::StaticClass(), UE::Mass::FSystemTypeTraits::Make<T>());
		}
	}

	/** Back-compat flavor for subsystem types that have no FMassSystem wrapper declared. */
	template <typename T> requires (UE::CDerivedFrom<std::remove_reference_t<T>, USubsystem> && !UE::Mass::CSystem<T>)
	UE_DEPRECATED(5.9, "Wrapper-less subsystem types are deprecated. Declare a FMassSystem wrapper for the subsystem with "
		"UE_DECLARE_MASS_SUBSYSTEM_WRAPPER + UE_DEFINE_MASS_SUBSYSTEM_WRAPPER. See MassSystem.h.")
	void OverrideSubsystemTraits(FSubsystemCollectionBase& Collection)
	{
		UE::Mass::Subsystems::RegisterSubsystemType(Collection, T::StaticClass(), UE::Mass::FSystemTypeTraits::Make<T>());
	}

	/**
	 * Tracks which initialization function had already been called. Requires the child classes to call Super implementation
	 * for their Initialize, PostInitialize, Deinitialize and OnWorldBeginPlayCalled overrides
	 */
	UE::Mass::Subsystems::FInitializationState InitializationState;
};

/**
 * The sole responsibility of this tickable world subsystem class is to serve functionality common to all
 * Mass-related UTickableWorldSubsystem-based subsystems, like whether the subsystems should get created at all.
 */
UCLASS(Abstract, config = Mass, defaultconfig, MinimalAPI)
class UMassTickableSubsystemBase : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	UE::Mass::Subsystems::FInitializationState GetInitializationState() const
	{
		return InitializationState;
	}

protected:
	//~USubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void PostInitialize() override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	//~End of USubsystem interface

	/**
	 * Registers given subsystem class as part of Mass type information. Needs to be called as part of Initialize override.
	 * Note that calling the function is only required if the registered traits differ from the parent class'.
	 * T can be the USubsystem-derived class itself or its FMassSystem wrapper struct.
	 */
	template <UE::Mass::CSystem T>
	void OverrideSubsystemTraits(FSubsystemCollectionBase& Collection)
	{
		if constexpr (std::is_base_of_v<FMassSystem, UE::Mass::Clean<T>>)
		{
			static_assert(requires { typename TMassSystemTraits<UE::Mass::Clean<T>>::FSubsystemClass; }
				, "The given FMassSystem type is not associated with a subsystem class. Declare the association with UE_DECLARE_MASS_SUBSYSTEM_WRAPPER. See MassSystem.h.");
			using FSubsystemClass = typename TMassSystemTraits<UE::Mass::Clean<T>>::FSubsystemClass;
			UE::Mass::Subsystems::RegisterSubsystemType(Collection, FSubsystemClass::StaticClass(), UE::Mass::FSystemTypeTraits::Make<FSubsystemClass>());
		}
		else
		{
			UE::Mass::Subsystems::RegisterSubsystemType(Collection, T::StaticClass(), UE::Mass::FSystemTypeTraits::Make<T>());
		}
	}

	/** Back-compat flavor for subsystem types that have no FMassSystem wrapper declared. */
	template <typename T> requires (UE::CDerivedFrom<std::remove_reference_t<T>, USubsystem> && !UE::Mass::CSystem<T>)
	UE_DEPRECATED(5.9, "Wrapper-less subsystem types are deprecated. Declare a FMassSystem wrapper for the subsystem with "
		"UE_DECLARE_MASS_SUBSYSTEM_WRAPPER + UE_DEFINE_MASS_SUBSYSTEM_WRAPPER. See MassSystem.h.")
	void OverrideSubsystemTraits(FSubsystemCollectionBase& Collection)
	{
		UE::Mass::Subsystems::RegisterSubsystemType(Collection, T::StaticClass(), UE::Mass::FSystemTypeTraits::Make<T>());
	}

	/**
	 * Needs to be called in Initialize for subsystems we want to behave properly when dynamically added after UWorld::BeginPlay
	 * (for example via GameplayFeatureActions). This is required for subsystems relying on their PostInitialize and/or OnWorldBeginPlay called.
	 */
	UE_API void HandleLateCreation();

private:
	/**
	 * Tracks which initialization function had already been called. Requires the child classes to call Super implementation
	 * for their Initialize, PostInitialize, Deinitialize and OnWorldBeginPlayCalled overrides
	 */
	UE::Mass::Subsystems::FInitializationState InitializationState;
};

#undef UE_API