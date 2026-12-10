// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Subsystems/WorldSubsystem.h"
#include "Mass/TypeManager.h"
#include "MassSystem.h"
#include "Subsystems/SubsystemCollection.h"
#include "MassCoreConcepts.h"
#include "Misc/NotNull.h"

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
	 * Whether worlds of the given type can host the Mass core: the entity manager, the signals and the end-of-frame presentation.
	 * Those are the default world subsystem types plus, in editor builds, the editor preview worlds.
	 * Content presented through Mass has to render there too (an asset editor viewport, a thumbnail).
	 * A game preview world is left out, and so is an editor preview world outside the editor.
	 * The other Mass subsystems keep the default types.
	 * A supported type can still wait for a request before it creates the core.
	 * See DoesCoreWaitForRequest.
	 */
	static UE_API bool DoesCoreSupportWorldType(EWorldType::Type WorldType);

	/**
	 * Whether worlds of the given type create their Mass core on request instead of with the world.
	 * Those are the editor preview worlds, in editor builds, unless Mass.OnDemandCoreInPreviewWorlds is off.
	 */
	static UE_API bool DoesCoreWaitForRequest(EWorldType::Type WorldType);

	/**
	 * Whether the core subsystems may be created for the given outer now.
	 * False only for a world whose type waits and whose core no request created yet.
	 * Both Mass subsystem base classes ask it, and any other class a request activates has to.
	 * Game thread only for a world whose type waits.
	 * A Mass subsystem outside the entry class's dependency chain is therefore not created in such a world, at its creation or by a request.
	 */
	static UE_API bool IsCoreCreationAllowed(const UObject* Outer);

	/**
	 * Whether the given world waits for a request that nothing made yet, while the Mass subsystems are allowed.
	 * A component that picks its presentation in such a world finds no Mass core, and the pick sticks.
	 * Game thread only for a world whose type waits.
	 */
	static UE_API bool IsCoreAwaitingRequest(const UWorld* World);

	/**
	 * Creates the Mass core subsystems of a world whose type waits for a request.
	 * Game thread only, on an initialized world that is not tearing down.
	 * The core has had its PostInitialize when the request returns, with two exceptions.
	 * A core requested before the world's PostInitialize pass over its subsystems has ended gets it from that pass.
	 * A core requested from the Initialize of a subsystem the world is adding gets it once that add is done, before that subsystem's own.
	 * On the game thread, a later call for the same world costs one subsystem lookup.
	 * The entry class's ShouldCreateSubsystem has to ask IsCoreCreationAllowed, as the two Mass subsystem base classes do.
	 * A class that does not is created with the world, and the request reports it through an ensure.
	 * @tparam TCoreEntrySubsystem the core world subsystem class to activate, whose InitializeDependency chain creates the rest
	 * @return whether the world's type waits and the world hosts an instance of TCoreEntrySubsystem afterwards
	 */
	template<UE::CDerivedFrom<UWorldSubsystem> TCoreEntrySubsystem>
	static bool RequestCoreForWorld(TNotNull<UWorld*> World)
	{
		return RequestCoreForWorld(World, TNotNull<UClass*>(TCoreEntrySubsystem::StaticClass()));
	}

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

	UE_DEPRECATED(6.0, "No longer needed: the world calls PostInitialize and OnWorldBeginPlay on a subsystem it is given late. Remove the call.")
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

private:
	/** The untyped body of RequestCoreForWorld, which trusts CoreEntryClass to be a world subsystem class. */
	static UE_API bool RequestCoreForWorld(TNotNull<UWorld*> World, TNotNull<UClass*> CoreEntryClass);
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

	UE_DEPRECATED(6.0, "No longer needed: the world calls PostInitialize and OnWorldBeginPlay on a subsystem it is given late. Remove the call.")
	UE_API void HandleLateCreation();

private:
	/**
	 * Tracks which initialization function had already been called. Requires the child classes to call Super implementation
	 * for their Initialize, PostInitialize, Deinitialize and OnWorldBeginPlayCalled overrides
	 */
	UE::Mass::Subsystems::FInitializationState InitializationState;
};

#undef UE_API