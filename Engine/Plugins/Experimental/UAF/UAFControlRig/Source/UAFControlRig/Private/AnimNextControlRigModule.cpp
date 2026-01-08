// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextControlRigModule.h"

#include "ControlRig.h"

#include "ControlRigTrait.h"
#include "Factory/AnimGraphFactory.h"
#include "Factory/AnimNextFactoryParams.h"
#include "Factory/SystemFactory.h"
#include "Injection/InjectionSiteTrait.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#if WITH_EDITORONLY_DATA
#include "ControlRigBlueprintLegacy.h"
#endif 
#include "Native/UAFSimplePrePhysicsGraphComponent.h"

#include "ControlRigBlueprintGeneratedClass.h"
#include "UAFControlRigAssetData.h"
#include "UAF/UAFAssetFactory.h"

struct FControlRigTraitSharedData;

namespace UE::UAF::ControlRig
{

#if WITH_EDITOR
FAnimNextControlRigModule::FOnObjectsReinstanced FAnimNextControlRigModule::OnObjectsReinstanced;
#endif

void FAnimNextControlRigModule::StartupModule()
{
#if WITH_EDITOR
	// Register thread safe delegates, which allows objects to safely register to these delegates which may be called from another thread.
	OnObjectsReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddLambda([this](const FReplacementObjectMap& ObjectMap)
		{
			if (OnObjectsReinstanced.IsBound())
			{
				OnObjectsReinstanced.Broadcast(ObjectMap);
			}
		});
#endif

	RegisterGraphFactories();
	RegisterSystemFactories();
	RegisterAssetData();
}

void FAnimNextControlRigModule::ShutdownModule()
{
	UnregisterAssetData();
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectsReinstanced.Remove(OnObjectsReinstancedHandle);
#endif
}

void FAnimNextControlRigModule::RegisterGraphFactories() const
{

	{
		FAnimNextFactoryParams Params;
		Params.PushPublicTraitStruct<FControlRigTraitSharedData>();

		FAnimGraphFactory::RegisterAsset<FUAFGraphFactoryAsset_ControlRig>(
		MoveTemp(Params),
		[](TConstStructView<FUAFGraphFactoryAsset_ControlRig> AssetData, const FFactoryParamsInitializerContext& InContext)
		{
			ensure(InContext.AccessStruct<FControlRigTraitSharedData>([&AssetData, &InContext](FControlRigTraitSharedData& InStruct)
			{
				InStruct.ControlRigClass = AssetData.Get().ControlRigClass;
			}));
		});
	}
}

void FAnimNextControlRigModule::RegisterSystemFactories() const
{
	{
		FUAFSystemFactoryParams Params;
		Params.AddComponent<FUAFSimplePrePhysicsGraphComponent>();
		Params.AddPublicVariablesStruct<FControlRigTraitSharedData>(); // Q: do I need this? or is it handled by the graph factory?
		Params.AddPublicVariablesStruct<FInjectionSiteTraitData>();

		// Register for cooked asset
		FSystemFactory::RegisterAsset<FUAFGraphFactoryAsset_ControlRig>(
			MoveTemp(Params),
			[](const FUAFGraphFactoryAsset_ControlRig& AssetData, const FSystemFactoryParamsInitializerContext& InContext)
				{
					ensure(InContext.AccessVariablesStruct<FInjectionSiteTraitData>([&AssetData, &InContext](FInjectionSiteTraitData& InStruct)
						{
							InStruct.Graph.Asset = AssetData.ControlRigClass;
						}));

					ensure(InContext.AccessVariablesStruct<FControlRigTraitSharedData>([&AssetData, &InContext](FControlRigTraitSharedData& InStruct)
						{
							InStruct.ControlRigClass = AssetData.ControlRigClass;
						}));
				});
	}
}

void FAnimNextControlRigModule::RegisterAssetData() const
{
#if WITH_EDITORONLY_DATA
	UE::UAF::FAssetDataFactory::RegisterAsset<FUAFGraphFactoryAsset_ControlRig, UControlRigBlueprint>(
		[](const UControlRigBlueprint* Blueprint)
			{
				return FUAFGraphFactoryAsset_ControlRig(Blueprint->GetControlRigClass());
			}) ;
#endif // WITH_EDITORONLY_DATA

	UE::UAF::FAssetDataFactory::RegisterAsset<FUAFGraphFactoryAsset_ControlRig, UControlRigBlueprintGeneratedClass>(
		[](const UControlRigBlueprintGeneratedClass* BlueprintClass)
			{
				return FUAFGraphFactoryAsset_ControlRig(const_cast<UControlRigBlueprintGeneratedClass*>(BlueprintClass));
			}) ;
}

void FAnimNextControlRigModule::UnregisterAssetData() const
{
#if WITH_EDITORONLY_DATA
	FAssetDataFactory::UnregisterAsset<FUAFGraphFactoryAsset_ControlRig, UControlRigBlueprint>();
#endif // WITH_EDITORONLY_DATA
	FAssetDataFactory::UnregisterAsset<FUAFGraphFactoryAsset_ControlRig, UControlRigBlueprintGeneratedClass>();
}
} // end namespace

IMPLEMENT_MODULE(UE::UAF::ControlRig::FAnimNextControlRigModule, UAFControlRig)
