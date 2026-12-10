// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#define UE_API CHAOSCLOTH_API

struct FManagedArrayCollection;

namespace Chaos
{
	namespace Softs
	{
		class FCollectionPropertyConstFacade;
		class FCollectionPropertyFacade;
		class FCollectionPropertyMutableFacade;
	}

	// Simulation configuration shared by all simulation types: one property collection per LOD
	class FSimulationConfigBase
	{
	public:
		UE_API FSimulationConfigBase();
		UE_API virtual ~FSimulationConfigBase();

		FSimulationConfigBase(const FSimulationConfigBase&) = delete;
		FSimulationConfigBase(FSimulationConfigBase&&) = delete;
		FSimulationConfigBase& operator=(const FSimulationConfigBase&) = delete;
		FSimulationConfigBase& operator=(FSimulationConfigBase&&) = delete;

		/**
		 * Initialize config from an array of property collections (one per LOD).
		 * The config always holds at least one LOD, and LODs without a source collection get the default schema.
		 * @param bForceDirty Whether to copy the source property collections even when they haven't changed.
		 * @param LODIndex The LOD to copy, or INDEX_NONE to copy all LODs.
		 */
		UE_API void Initialize(const TArray<TSharedPtr<const FManagedArrayCollection>>& InPropertyCollections, bool bForceDirty = false, int32 LODIndex = INDEX_NONE);

		/** Return a property collection facade for reading properties from this configuration. Out-of-range LOD indices are clamped into range (INDEX_NONE silently maps to LOD 0). */
		UE_API const Softs::FCollectionPropertyConstFacade& GetProperties(int32 LODIndex) const;

		/** Return a property collection facade for setting properties for this configuration. Out-of-range LOD indices are clamped into range (INDEX_NONE silently maps to LOD 0). */
		UE_API Softs::FCollectionPropertyFacade& GetProperties(int32 LODIndex);

		/** Return this configuration's internal property collection. Out-of-range LOD indices are clamped into range (INDEX_NONE silently maps to LOD 0). */
		UE_API TSharedPtr<const FManagedArrayCollection> GetPropertyCollection(int32 LODIndex) const;

		int32 GetNumLODs() const { return PropertyCollections.Num(); }

		bool IsValidLOD(int32 LODIndex) const { return Properties.IsValidIndex(LODIndex); }

		template<typename FunctionType>
		void ForAllProperties(FunctionType Func)
		{
			for (TUniquePtr<Softs::FCollectionPropertyMutableFacade>& Property : Properties)
			{
				Func((Softs::FCollectionPropertyFacade&)(*Property));
			}
		}

		template<typename FunctionType>
		void ForAllProperties(FunctionType Func) const
		{
			for (const TUniquePtr<Softs::FCollectionPropertyMutableFacade>& Property : Properties)
			{
				Func((Softs::FCollectionPropertyConstFacade&)(*Property));
			}
		}

		inline static const FName UseLegacyConfigName = TEXT("UseLegacyConfig");

	protected:
		/** Make this config a single LOD with an empty property collection, and return its facade for the caller to fill. */
		Softs::FCollectionPropertyMutableFacade& ResetToSingleLOD();

	private:
		int32 ClampLODIndex(int32 LODIndex) const;

		TArray<TSharedPtr<FManagedArrayCollection>> PropertyCollections;
		TArray<TUniquePtr<Softs::FCollectionPropertyMutableFacade>> Properties;
	};
} // namespace Chaos

#undef UE_API
