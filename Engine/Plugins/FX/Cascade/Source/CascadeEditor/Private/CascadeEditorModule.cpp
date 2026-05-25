// Copyright Epic Games, Inc. All Rights Reserved.

#include "CascadeEditorModule.h"

#include "CascadeEditor.h"
#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "HAL/Platform.h"
#include "HAL/PlatformCrt.h"
#include "Modules/ModuleManager.h"
#include "ParticleHelper.h"
#include "ParticleModuleDetails.h"
#include "ParticleSysParamStructCustomization.h"
#include "Particles/ParticleSystem.h"
#include "Particles/ParticleSystemComponent.h"
#include "ParticleSystemComponentBroker.h"
#include "ParticleSystemComponentDetails.h"
#include "PropertyEditorModule.h"

class IToolkitHost;

const FName CascadeAppIdentifier = FName(TEXT("CascadeApp"));

/*-----------------------------------------------------------------------------
   FCascadeEditorModule
-----------------------------------------------------------------------------*/

class FCascadeEditorModule : public ICascadeModule
{
public:
	/** Constructor, set up console commands and variables **/
	FCascadeEditorModule()
	{
	}

	/** Called right after the module DLL has been loaded and the module object has been created */
	virtual void StartupModule() override
	{
		MenuExtensibilityManager = MakeShareable(new FExtensibilityManager);
		ToolBarExtensibilityManager = MakeShareable(new FExtensibilityManager);

		UParticleSystemComponent::OnSystemPreActivationChange.AddStatic(&FCascadeEditor::OnComponentActivationChange);

		ParticleSystemComponentBroker = MakeShareable(new FParticleSystemComponentBroker);
		FComponentAssetBrokerage::RegisterBroker(ParticleSystemComponentBroker, UParticleSystemComponent::StaticClass(), true, true);

		RegisterParticleModuleCustomizations();
	}

	/** Called before the module is unloaded, right before the module object is destroyed. */
	virtual void ShutdownModule() override
	{
		UnregisterParticleModuleCustomizations();

		FComponentAssetBrokerage::UnregisterBroker(ParticleSystemComponentBroker);

		MenuExtensibilityManager.Reset();
		ToolBarExtensibilityManager.Reset();
	}

	void RegisterParticleModuleCustomizations()
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

		auto RegisterClass = [&PropertyModule, this](FName ClassName, FOnGetDetailCustomizationInstance Delegate)
		{
			PropertyModule.RegisterCustomClassLayout(ClassName, Delegate);
			RegisteredParticleModuleClassNames.Add(ClassName);
		};

		auto RegisterPropertyType = [&PropertyModule, this](FName PropertyTypeName, FOnGetPropertyTypeCustomizationInstance Delegate)
		{
			PropertyModule.RegisterCustomPropertyTypeLayout(PropertyTypeName, Delegate);
			RegisteredParticlePropertyTypeNames.Add(PropertyTypeName);
		};

		RegisterClass("ParticleModuleRequired", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleModuleRequiredDetails::MakeInstance));
		RegisterClass("ParticleModuleSubUV", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleModuleSubUVDetails::MakeInstance));
		RegisterClass("ParticleModuleAccelerationDrag", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleModuleAccelerationDragDetails::MakeInstance));
		RegisterClass("ParticleModuleAcceleration", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleModuleAccelerationDetails::MakeInstance));
		RegisterClass("ParticleModuleAccelerationDragScaleOverLife", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleModuleAccelerationDragScaleOverLifeDetails::MakeInstance));
		RegisterClass("ParticleModuleCollisionGPU", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleModuleCollisionGPUDetails::MakeInstance));
		RegisterClass("ParticleModuleOrbit", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleModuleOrbitDetails::MakeInstance));
		RegisterClass("ParticleModuleSizeMultiplyLife", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleModuleSizeMultiplyLifeDetails::MakeInstance));
		RegisterClass("ParticleModuleSizeScale", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleModuleSizeScaleDetails::MakeInstance));
		RegisterClass("ParticleModuleVectorFieldScale", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleModuleVectorFieldScaleDetails::MakeInstance));
		RegisterClass("ParticleModuleVectorFieldScaleOverLife", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleModuleVectorFieldScaleOverLifeDetails::MakeInstance));

		RegisterClass("ParticleSystemComponent", FOnGetDetailCustomizationInstance::CreateStatic(&FParticleSystemComponentDetails::MakeInstance));

		RegisterPropertyType("ParticleSysParam", FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FParticleSysParamStructCustomization::MakeInstance));

		PropertyModule.NotifyCustomizationModuleChanged();
	}

	void UnregisterParticleModuleCustomizations()
	{
		if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
		{
			for (const FName& ClassName : RegisteredParticleModuleClassNames)
			{
				PropertyModule->UnregisterCustomClassLayout(ClassName);
			}
			for (const FName& PropertyTypeName : RegisteredParticlePropertyTypeNames)
			{
				PropertyModule->UnregisterCustomPropertyTypeLayout(PropertyTypeName);
			}
			PropertyModule->NotifyCustomizationModuleChanged();
		}
		RegisteredParticleModuleClassNames.Reset();
		RegisteredParticlePropertyTypeNames.Reset();
	}

	virtual TSharedRef<ICascadeEditor> CreateCascade(const EToolkitMode::Type Mode, const TSharedPtr< IToolkitHost >& InitToolkitHost, UParticleSystem* ParticleSystem) override
	{
		TSharedRef<FCascadeEditor> NewCascade(new FCascadeEditor());
		NewCascade->InitCascade(Mode, InitToolkitHost, ParticleSystem);
		CascadeToolkits.Add(&*NewCascade);
		return NewCascade;
	}

	virtual void CascadeClosed(FCascadeEditor* CascadeInstance) override
	{
		CascadeToolkits.Remove(CascadeInstance);
	}

	virtual void RefreshCascade(UParticleSystem* ParticleSystem) override
	{
		for (int32 Idx = 0; Idx < CascadeToolkits.Num(); ++Idx)
		{
			if (CascadeToolkits[Idx]->GetParticleSystem() == ParticleSystem)
			{
				CascadeToolkits[Idx]->ForceUpdate();
			}
		}
	}

	virtual void ConvertModulesToSeeded(UParticleSystem* ParticleSystem) override
	{
		//Have to reset all existing component using this system.
		FParticleResetContext ResetCtx;
		ResetCtx.AddTemplate(ParticleSystem);

		FCascadeEditor::ConvertAllModulesToSeeded( ParticleSystem );
	}

	/** Gets the extensibility managers for outside entities to extend static mesh editor's menus and toolbars */
	virtual TSharedPtr<FExtensibilityManager> GetMenuExtensibilityManager() override { return MenuExtensibilityManager; }
	virtual TSharedPtr<FExtensibilityManager> GetToolBarExtensibilityManager() override { return ToolBarExtensibilityManager; }

private:
	TSharedPtr<FExtensibilityManager> MenuExtensibilityManager;
	TSharedPtr<FExtensibilityManager> ToolBarExtensibilityManager;

	/** List of open Cascade toolkits */
	TArray<FCascadeEditor*> CascadeToolkits;

	TSharedPtr<FParticleSystemComponentBroker> ParticleSystemComponentBroker;

	TArray<FName> RegisteredParticleModuleClassNames;
	TArray<FName> RegisteredParticlePropertyTypeNames;
};

IMPLEMENT_MODULE(FCascadeEditorModule, CascadeEditor);
