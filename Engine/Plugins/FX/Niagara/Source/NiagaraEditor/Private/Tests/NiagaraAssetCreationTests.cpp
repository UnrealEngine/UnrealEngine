// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraAssetCreation.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/Array.h"
#include "EditApi/NiagaraEditApiAssets.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "NiagaraEmitter.h"
#include "NiagaraGraph.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

BEGIN_DEFINE_SPEC(FNiagaraAssetCreationSpec, "Niagara.Editor.AssetOperations.AssetCreation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	FString Folder;
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UNiagaraEmitter> Emitter;
END_DEFINE_SPEC(FNiagaraAssetCreationSpec)

void FNiagaraAssetCreationSpec::Define()
{
	BeforeEach([this]()
	{
		Folder = TEXT("/Game/Automation/NiagaraCreation_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	});

	AfterEach([this]()
	{
		if (System.IsValid())
		{
			System->KillAllActiveCompilations();
		}
		for (UObject* Asset : { static_cast<UObject*>(System.Get()), static_cast<UObject*>(Emitter.Get()) })
		{
			if (Asset != nullptr)
			{
				FAssetRegistryModule::AssetDeleted(Asset);
				Asset->ClearFlags(RF_Public | RF_Standalone);
				Asset->GetOutermost()->SetDirtyFlag(false);
				Asset->MarkAsGarbage();
			}
		}
		System.Reset();
		Emitter.Reset();
	});

	It("Returns registered unsaved assets with the factory graphs", [this]()
	{
		FText Error;
		System.Reset(UE::Niagara::AssetOperations::CreateSystemAsset(TEXT("NS_Created"), Folder, nullptr, Error));
		if (!TestNotNull(TEXT("System created"), System.Get()))
		{
			AddError(Error.ToString());
			return;
		}
		TestTrue(TEXT("Success clears diagnostic"), Error.IsEmpty());
		TestEqual(TEXT("Exact system destination"), System->GetPathName(), Folder + TEXT("/NS_Created.NS_Created"));
		TestTrue(TEXT("System package is dirty"), System->GetOutermost()->IsDirty());
		TestFalse(TEXT("Creation does not save"), FPackageName::DoesPackageExist(System->GetOutermost()->GetName()));
		TestTrue(TEXT("New system has no emitter instances"), System->GetEmitterHandles().IsEmpty());
		const UNiagaraScriptSource* SystemSource = Cast<UNiagaraScriptSource>(System->GetSystemSpawnScript()->GetLatestSource());
		if (TestNotNull(TEXT("System graph source"), SystemSource) && TestNotNull(TEXT("System graph"), SystemSource->NodeGraph.Get()))
		{
			TestNotNull(TEXT("System spawn output initialized"), SystemSource->NodeGraph->FindOutputNode(ENiagaraScriptUsage::SystemSpawnScript));
			TestNotNull(TEXT("System update output initialized"), SystemSource->NodeGraph->FindOutputNode(ENiagaraScriptUsage::SystemUpdateScript));
		}
		TArray<FAssetData> Assets;
		IAssetRegistry::GetChecked().GetAssetsByPackageName(System->GetOutermost()->GetFName(), Assets);
		TestEqual(TEXT("Registered before return"), Assets.Num(), 1);

		Emitter.Reset(UE::Niagara::AssetOperations::CreateEmitterAsset(TEXT("NE_Created"), Folder, nullptr, Error));
		if (!TestNotNull(TEXT("Emitter created"), Emitter.Get()))
		{
			AddError(Error.ToString());
			return;
		}
		TestEqual(TEXT("Exact emitter destination"), Emitter->GetPathName(), Folder + TEXT("/NE_Created.NE_Created"));
		const FVersionedNiagaraEmitterData* Data = Emitter->GetLatestEmitterData();
		if (TestNotNull(TEXT("Emitter version initialized"), Data))
		{
			const UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Data->GraphSource);
			if (TestNotNull(TEXT("Emitter graph source"), Source) && TestNotNull(TEXT("Emitter graph"), Source->NodeGraph.Get()))
			{
				TestNotNull(TEXT("Particle spawn output initialized"), Source->NodeGraph->FindOutputNode(ENiagaraScriptUsage::ParticleSpawnScript));
				TestNotNull(TEXT("Particle update output initialized"), Source->NodeGraph->FindOutputNode(ENiagaraScriptUsage::ParticleUpdateScript));
			}
			TestFalse(TEXT("Default renderer initialized"), Data->GetRenderers().IsEmpty());
		}
		TestTrue(TEXT("Emitter creation does not insert an instance"), System->GetEmitterHandles().IsEmpty());
	});

	It("Creates script assets of the usages the content browser offers", [this]()
	{
		FText Error;
		for (ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::Module, ENiagaraScriptUsage::DynamicInput, ENiagaraScriptUsage::Function })
		{
			const FString Name = FString::Printf(TEXT("NS_Script%d"), static_cast<int32>(Usage));
			UNiagaraScript* Created = UE::Niagara::AssetOperations::CreateScriptAsset(Name, Folder, Usage, Error);
			if (!TestNotNull(FString::Printf(TEXT("%s created"), *Name), Created))
			{
				AddError(Error.ToString());
				continue;
			}
			TestEqual(TEXT("With the usage asked for"), Created->GetUsage(), Usage);
			TestEqual(TEXT("At the destination"), Created->GetPathName(), Folder + TEXT("/") + Name + TEXT(".") + Name);
			TestNotNull(TEXT("With a graph"), Created->GetLatestSource());
			FAssetRegistryModule::AssetDeleted(Created);
			Created->ClearFlags(RF_Public | RF_Standalone);
			Created->GetOutermost()->SetDirtyFlag(false);
			Created->MarkAsGarbage();
		}
		TestNull(TEXT("A particle script usage is refused"), UE::Niagara::AssetOperations::CreateScriptAsset(TEXT("NS_Update"), Folder, ENiagaraScriptUsage::ParticleUpdateScript, Error));
		TestTrue(TEXT("Saying why"), Error.ToString().Contains(TEXT("module, dynamic input or function")));
		TestNull(TEXT("And creates no package"), FindPackage(nullptr, *(Folder + TEXT("/NS_Update"))));
	});

	It("Rejects invalid destinations before creating a package", [this]()
	{
		struct FInvalidDestination
		{
			FString Name;
			FString Path;
		};
		const FInvalidDestination Cases[] = {
			{ TEXT(""), Folder },
			{ TEXT("None"), Folder },
			{ TEXT("Invalid Name"), Folder },
			{ FString::ChrN(NAME_SIZE, 'A'), Folder },
			{ TEXT("NS_Invalid"), TEXT("Relative/Folder") },
			{ TEXT("NS_Invalid"), TEXT("/UnMountedNiagaraTest/Folder") },
			{ TEXT("NS_Invalid"), Folder + TEXT("/") },
			{ TEXT("NS_Invalid"), Folder + TEXT("/../Other") }
		};
		for (const FInvalidDestination& Destination : Cases)
		{
			FText Error;
			TestNull(TEXT("Invalid system destination rejected"), UE::Niagara::AssetOperations::CreateSystemAsset(Destination.Name, Destination.Path, nullptr, Error));
			TestFalse(TEXT("System rejection explains failure"), Error.IsEmpty());
			TestNull(TEXT("Invalid emitter destination rejected"), UE::Niagara::AssetOperations::CreateEmitterAsset(Destination.Name, Destination.Path, nullptr, Error));
			TestFalse(TEXT("Emitter rejection explains failure"), Error.IsEmpty());
		}
		TestNull(TEXT("No normalized package created"), FindPackage(nullptr, *(Folder + TEXT("/NS_Invalid"))));
	});

	It("Preserves an occupied destination across either asset kind", [this]()
	{
		FText Error;
		System.Reset(UE::Niagara::AssetOperations::CreateSystemAsset(TEXT("NS_Occupied"), Folder, nullptr, Error));
		if (!TestNotNull(TEXT("Original system created"), System.Get()))
		{
			AddError(Error.ToString());
			return;
		}
		System->GetOutermost()->SetDirtyFlag(false);
		TestNull(TEXT("Duplicate system rejected"), UE::Niagara::AssetOperations::CreateSystemAsset(TEXT("NS_Occupied"), Folder, nullptr, Error));
		TestTrue(TEXT("Collision diagnostic"), Error.ToString().Contains(TEXT("already exists")));
		TestNull(TEXT("Different asset class rejected"), UE::Niagara::AssetOperations::CreateEmitterAsset(TEXT("NS_Occupied"), Folder, nullptr, Error));
		TestEqual(TEXT("Original object preserved"), FindObject<UNiagaraSystem>(nullptr, *System->GetPathName()), System.Get());
		TestFalse(TEXT("Rejection does not dirty original"), System->GetOutermost()->IsDirty());
	});

	It("Creates from a template through api.assets and raises the operation's errors", [this]()
	{
		UNiagaraEditApiAssets* Api = NewObject<UNiagaraEditApiAssets>();
		UNiagaraEmitter* Fountain = LoadObject<UNiagaraEmitter>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Emitters/Fountain.Fountain"));
		if (!TestNotNull(TEXT("Fountain template loads"), Fountain))
		{
			return;
		}
		Emitter.Reset(Api->CreateEmitter(TEXT("NE_FromTemplate"), Folder, Fountain));
		if (!TestNotNull(TEXT("Emitter created from the template"), Emitter.Get()))
		{
			return;
		}
		TestEqual(TEXT("The copy has the template's renderers"), Emitter->GetLatestEmitterData()->GetRenderers().Num(), Fountain->GetLatestEmitterData()->GetRenderers().Num());
		TestNull(TEXT("A template that is not inheritable is copied"), Emitter->GetLatestEmitterData()->GetParent().Emitter);

		LOG_SCOPE_VERBOSITY_OVERRIDE(LogScript, ELogVerbosity::Error);
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([this, Api]() { Api->CreateSystem(TEXT("NE_FromTemplate"), Folder); });
		TestTrue(TEXT("An occupied destination raises a script error"), Capture.GetCapturedMessage().Contains(TEXT("already exists")));

		FScopedScriptExceptionCapture NotAsset;
		UNiagaraEmitter* Unsaved = NewObject<UNiagaraEmitter>();
		FScopedScriptExceptionCapture::CallWithinScriptContext([this, Api, Unsaved]() { Api->CreateEmitter(TEXT("NE_FromUnsaved"), Folder, Unsaved); });
		TestTrue(TEXT("A template that is not an asset raises a script error"), NotAsset.GetCapturedMessage().Contains(TEXT("not an emitter asset")));
		TestNull(TEXT("And creates nothing"), FindPackage(nullptr, *(Folder + TEXT("/NE_FromUnsaved"))));
	});

	It("Creates each kind of script asset through api.assets", [this]()
	{
		UNiagaraEditApiAssets* Api = NewObject<UNiagaraEditApiAssets>();
		const TPair<ENiagaraEditApiScriptAssetKind, ENiagaraScriptUsage> Kinds[] = { { ENiagaraEditApiScriptAssetKind::Module, ENiagaraScriptUsage::Module }, { ENiagaraEditApiScriptAssetKind::DynamicInput, ENiagaraScriptUsage::DynamicInput }, { ENiagaraEditApiScriptAssetKind::Function, ENiagaraScriptUsage::Function } };
		for (const TPair<ENiagaraEditApiScriptAssetKind, ENiagaraScriptUsage>& Kind : Kinds)
		{
			const FString Name = FString::Printf(TEXT("NS_ApiScript%d"), static_cast<int32>(Kind.Key));
			UNiagaraScript* Created = Api->CreateScript(Name, Folder, Kind.Key);
			if (!TestNotNull(FString::Printf(TEXT("%s created"), *Name), Created))
			{
				continue;
			}
			TestEqual(TEXT("With the usage of its kind"), Created->GetUsage(), Kind.Value);
			FAssetRegistryModule::AssetDeleted(Created);
			Created->ClearFlags(RF_Public | RF_Standalone);
			Created->GetOutermost()->SetDirtyFlag(false);
			Created->MarkAsGarbage();
		}

		System.Reset(Api->CreateSystem(TEXT("NS_Occupied"), Folder));
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogScript, ELogVerbosity::Error);
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([this, Api]() { Api->CreateScript(TEXT("NS_Occupied"), Folder, ENiagaraEditApiScriptAssetKind::Module); });
		TestTrue(TEXT("An occupied destination raises a script error"), Capture.GetCapturedMessage().Contains(TEXT("already exists")));
	});
}

#endif
