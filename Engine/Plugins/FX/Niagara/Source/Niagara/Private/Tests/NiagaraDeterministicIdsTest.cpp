// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Misc/Guid.h"
#include "NiagaraDeterministicIds.h"
#include "NiagaraRendererPropertiesPrivate.h"
#include "NiagaraSimulationStageBase.h"
#include "StaticParameterSet.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDeterministicIdsLoadMergeIdTest, "System.Plugins.Niagara.DeterministicIds.MergeIdOfLoadCreatedObjectIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraDeterministicIdsLoadMergeIdTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::DeterministicIds;

	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraIdsTest_%s"), *FGuid::NewGuid().ToString()));
	auto CreateStageDuringLoad = [Package]()
	{
		FLoadFixupScope LoadFixupScope(ELoadFixupSource::SavedData);
		UNiagaraSimulationStageGeneric* Stage = NewObject<UNiagaraSimulationStageGeneric>(Package, FName("Stage"));
		const FGuid MergeId = Stage->GetMergeId();
		Stage->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		Stage->MarkAsGarbage();
		return MergeId;
	};

	TestEqual(TEXT("A stage created by a load fix-up at the same path gets the same MergeId"), CreateStageDuringLoad(), CreateStageDuringLoad());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDeterministicIdsRendererMICTest, "System.Plugins.Niagara.DeterministicIds.RendererMICIdsAreStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraDeterministicIdsRendererMICTest::RunTest(const FString& Parameters)
{
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraIdsTest_%s"), *FGuid::NewGuid().ToString()));

	// Builds a renderer MIC the way UpdateMaterialParametersMIC does, after PostEditChange assigned random ids, and returns its ids.
	auto BuildMIC = [Package](bool bSwitchValue)
	{
		UMaterialInstanceConstant* MIC = NewObject<UMaterialInstanceConstant>(Package, FName("M_Test_MIC"));
		MIC->Parent = UMaterial::GetDefaultMaterial(MD_Surface);
		MIC->SetLightingGuid();
		MIC->GetPartial<FMaterialInstanceConstantBuildData>().ParameterStateId = FGuid::NewGuid();

		FStaticParameterSet StaticParameters;
		StaticParameters.StaticSwitchParameters.Emplace(FMaterialParameterInfo(FName("Switch")), bSwitchValue, true, FGuid());
		NiagaraRendererPropertiesPrivate::SetDeterministicMICIds(*MIC, StaticParameters);

		const TPair<FGuid, FGuid> Ids(MIC->GetLightingGuid(), MIC->GetPartial<FMaterialInstanceConstantBuildData>().ParameterStateId);
		MIC->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		MIC->MarkAsGarbage();
		return Ids;
	};

	const TPair<FGuid, FGuid> FirstIds = BuildMIC(true);
	const TPair<FGuid, FGuid> SecondIds = BuildMIC(true);
	const TPair<FGuid, FGuid> OtherSwitchIds = BuildMIC(false);
	TestEqual(TEXT("A MIC rebuilt at the same path from the same inputs gets the same LightingGuid"), SecondIds.Key, FirstIds.Key);
	TestEqual(TEXT("A MIC rebuilt at the same path from the same inputs gets the same ParameterStateId"), SecondIds.Value, FirstIds.Value);
	TestNotEqual(TEXT("A different static switch value gives a different ParameterStateId"), OtherSwitchIds.Value, FirstIds.Value);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
