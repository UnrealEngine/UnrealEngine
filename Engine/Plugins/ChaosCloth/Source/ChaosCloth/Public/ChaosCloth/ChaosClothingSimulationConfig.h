// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "ChaosCloth/ChaosSimulationConfigBase.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

struct FManagedArrayCollection;
class UChaosClothConfig;
class UChaosClothSharedSimConfig;

namespace Chaos
{
	namespace Softs
	{
		class FCollectionPropertyConstFacade;
		class FCollectionPropertyFacade;
		class FCollectionPropertyMutableFacade;
	}

	// Cloth simulation properties
	class FClothingSimulationConfig final : public FSimulationConfigBase
	{
	public:
		CHAOSCLOTH_API FClothingSimulationConfig();
		CHAOSCLOTH_API FClothingSimulationConfig(const TArray<TSharedPtr<const FManagedArrayCollection>>& InPropertyCollections);

		CHAOSCLOTH_API virtual ~FClothingSimulationConfig() override;

		FClothingSimulationConfig(const FClothingSimulationConfig&) = delete;
		FClothingSimulationConfig(FClothingSimulationConfig&&) = delete;
		FClothingSimulationConfig& operator=(const FClothingSimulationConfig&) = delete;
		FClothingSimulationConfig& operator=(FClothingSimulationConfig&&) = delete;

		/**
		 * Initialize configuration from cloth config UObjects.
		 * @param ClothConfig The cloth config UObject.
		 * @param ClothSharedConfig The cloth solver shared config UObject.
		 * @param bUseLegacyConfig Whether to make the config a legacy cloth config, so that the constraints disable themselves with missing masks, ...etc.
		 */
		CHAOSCLOTH_API void Initialize(const UChaosClothConfig* ClothConfig, const UChaosClothSharedSimConfig* ClothSharedConfig, bool bUseLegacyConfig = false);

		/** Initialize config from an array of property collections (one per LOD). */
		using FSimulationConfigBase::Initialize;

		/** Return a property collection facade for reading properties from this configuration. Legacy single LOD configs return their only LOD for any index. */
		const Softs::FCollectionPropertyConstFacade& GetProperties(int32 LODIndex) const
		{
			return FSimulationConfigBase::GetProperties(bIsLegacySingleLOD ? 0 : LODIndex);
		}
		const Softs::FCollectionPropertyConstFacade& GetProperties() const
		{
			ensureMsgf(bIsLegacySingleLOD, TEXT("LODIndex-less version should only be used with legacy single LOD configs."));
			return GetProperties(0);
		}

		/** Return a property collection facade for setting properties for this configuration. Legacy single LOD configs return their only LOD for any index. */
		Softs::FCollectionPropertyFacade& GetProperties(int32 LODIndex)
		{
			return FSimulationConfigBase::GetProperties(bIsLegacySingleLOD ? 0 : LODIndex);
		}
		Softs::FCollectionPropertyFacade& GetProperties()
		{
			ensureMsgf(bIsLegacySingleLOD, TEXT("LODIndex-less version should only be used with legacy single LOD configs."));
			return GetProperties(0);
		}

		/** Return this configuration's internal property collection. Legacy single LOD configs return their only LOD for any index. */
		TSharedPtr<const FManagedArrayCollection> GetPropertyCollection(int32 LODIndex) const
		{
			return FSimulationConfigBase::GetPropertyCollection(bIsLegacySingleLOD ? 0 : LODIndex);
		}
		TSharedPtr<const FManagedArrayCollection> GetPropertyCollection() const
		{
			ensureMsgf(bIsLegacySingleLOD, TEXT("LODIndex-less version should only be used with legacy single LOD configs."));
			return GetPropertyCollection(0);
		}

		bool IsLegacySingleLOD() const { return bIsLegacySingleLOD; }
		bool IsValidLOD(int32 LODIndex) const
		{
			return bIsLegacySingleLOD ? true : FSimulationConfigBase::IsValidLOD(LODIndex);
		}

	private:
		bool bIsLegacySingleLOD = false;
	};
} // namespace Chaos
