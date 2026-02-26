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

#if WITH_EDITOR
#include "AnimNextControlRigVariableProvider.h"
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

	VariableProvider = MakeShared<FAnimNextControlRigVariableProvider>();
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

	VariableProvider.Reset();
#endif
}

void FAnimNextControlRigModule::RegisterGraphFactories() const
{

	{
		FAnimNextFactoryParams Params;
		Params.AddTraitStruct<FControlRigTraitSharedData>(ETraitVariableMapping::All, 0);

		FAnimGraphFactory::RegisterAsset<FUAFGraphFactoryAsset_ControlRig>(
		MoveTemp(Params),
		[](TConstStructView<FUAFGraphFactoryAsset_ControlRig> AssetData, const FFactoryParamsInitializerContext& InContext)
		{
			ensure(InContext.AccessTraitStruct<FControlRigTraitSharedData>(0, [&AssetData, &InContext](FControlRigTraitSharedData& InStruct)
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

void FAnimNextControlRigModule::RegisterAssetData()
{
#if WITH_EDITORONLY_DATA
	ControlRigBlueprintClassPath = UE::UAF::FAssetDataFactory::RegisterAsset<FUAFGraphFactoryAsset_ControlRig, UControlRigBlueprint>(
		[](const UControlRigBlueprint* Blueprint)
			{
				return FUAFGraphFactoryAsset_ControlRig(Blueprint->GetControlRigAssetReference().GetBlueprintClass());
			}) ;
#endif // WITH_EDITORONLY_DATA

	ControlRigBlueprintGeneratedClassPath = UE::UAF::FAssetDataFactory::RegisterAsset<FUAFGraphFactoryAsset_ControlRig, UControlRigBlueprintGeneratedClass>(
		[](const UControlRigBlueprintGeneratedClass* BlueprintClass)
			{
				return FUAFGraphFactoryAsset_ControlRig(const_cast<UControlRigBlueprintGeneratedClass*>(BlueprintClass));
			}) ;
}

void FAnimNextControlRigModule::UnregisterAssetData() const
{
#if WITH_EDITORONLY_DATA
	FAssetDataFactory::UnregisterAsset(ControlRigBlueprintClassPath);
#endif // WITH_EDITORONLY_DATA
	FAssetDataFactory::UnregisterAsset(ControlRigBlueprintGeneratedClassPath);
}
} // end namespace

IMPLEMENT_MODULE(UE::UAF::ControlRig::FAnimNextControlRigModule, UAFControlRig)
