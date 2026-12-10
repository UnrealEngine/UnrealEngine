// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/DeformableAssetPrivate.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "ChaosDeformable/DeformableComponentCacheAdapter.h"
#include "ChaosDeformable/DeformableSKMClothingSimulation.h"
#include "Chaos/Adapters/CacheAdapter.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#if WITH_EDITOR
#include "PropertyEditorModule.h"
#endif

DEFINE_LOG_CATEGORY(LogChaosDeformableAsset);

#define LOCTEXT_NAMESPACE "DeformableAssetEngineModule"

namespace UE::Chaos::Deformable
{
	class FDeformableAssetEngineModule
		: public IModuleInterface
		, public IClothingSimulationFactoryClassProvider
	{
	public:
		virtual void StartupModule() override
		{
			DeformableComponentCacheAdapter = MakeUnique<FDeformableComponentCacheAdapter>();
			::Chaos::RegisterAdapter(DeformableComponentCacheAdapter.Get());

#if WITH_EDITOR
			// Add the Cloth Component "Cloth Sim" section to the Details panel UI
			FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
			const TSharedPtr<FPropertySection> Section = PropertyModule.FindOrCreateSection(UDeformableComponent::StaticClass()->GetFName(), TEXT("ClothSim"), LOCTEXT("ClothSim", "Cloth Sim"));
			Section->AddCategory("Cloth Component");
			PropertyModule.NotifyCustomizationModuleChanged();
#endif
			// Let skeletal mesh components discover the deformable simulation for UDeformableSKMClothingAsset clothing data
			IModularFeatures::Get().RegisterModularFeature(IClothingSimulationFactoryClassProvider::FeatureName, static_cast<IClothingSimulationFactoryClassProvider*>(this));
		}

		virtual void ShutdownModule() override
		{
			::Chaos::UnregisterAdapter(DeformableComponentCacheAdapter.Get());
			IModularFeatures::Get().UnregisterModularFeature(IClothingSimulationFactoryClassProvider::FeatureName, static_cast<IClothingSimulationFactoryClassProvider*>(this));
#if WITH_EDITOR
			if (UObjectInitialized())
			{
				// Remove sections
				FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
				PropertyModule.RemoveSection(UDeformableComponent::StaticClass()->GetFName(), TEXT("ClothSim"));
			}
#endif
		}

		//~ Begin IClothingSimulationFactoryClassProvider
		virtual TSubclassOf<UClothingSimulationFactory> GetClothingSimulationFactoryClass() const override
		{
			return UDeformableSKMClothingSimulationFactory::StaticClass();
		}
		//~ End IClothingSimulationFactoryClassProvider

	private:
		TUniquePtr<FDeformableComponentCacheAdapter> DeformableComponentCacheAdapter;
	};
}
IMPLEMENT_MODULE(UE::Chaos::Deformable::FDeformableAssetEngineModule, ChaosDeformableEngine);

#undef LOCTEXT_NAMESPACE
