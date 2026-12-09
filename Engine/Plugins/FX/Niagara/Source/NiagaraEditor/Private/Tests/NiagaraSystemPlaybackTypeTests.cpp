// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemPlaybackTypeResolver.h"
#include "UObject/UObjectGlobals.h"

namespace NiagaraSystemPlaybackTypeTests
{
	const TCHAR* PlaybackTypeToString(ENiagaraSystemPlaybackType PlaybackType)
	{
		switch (PlaybackType)
		{
			case ENiagaraSystemPlaybackType::OneShot:		return TEXT("OneShot");
			case ENiagaraSystemPlaybackType::Continuous:	return TEXT("Continuous");
			default:										return TEXT("Undefined");
		}
	}

	bool TestTemplate(FAutomationTestBase& Test, const TCHAR* SystemPath, ENiagaraEmitterMode ExpectedEmitterMode, ENiagaraSystemPlaybackType ExpectedPlaybackType, ENiagaraPlaybackTypeReasonCode ExpectedReason)
	{
		const UNiagaraSystem* System = LoadObject<UNiagaraSystem>(nullptr, SystemPath);
		if (!Test.TestNotNull(FString::Printf(TEXT("Load %s"), SystemPath), System))
		{
			return false;
		}

		for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
		{
			if (Handle.GetIsEnabled())
			{
				Test.TestTrue(FString::Printf(TEXT("Emitter %s has the expected mode"), *Handle.GetUniqueInstanceName()), Handle.GetEmitterMode() == ExpectedEmitterMode);
			}
		}

		const FNiagaraPlaybackTypeResult Result = FNiagaraSystemPlaybackTypeResolver::Resolve(*System);
		for (const FNiagaraPlaybackTypeReason& Reason : Result.Reasons)
		{
			Test.AddInfo(FString::Printf(TEXT("%s [%s] %s"), LexToString(Reason.Code), *Reason.EmitterName.ToString(), *Reason.Text));
		}
		Test.TestEqual(TEXT("Resolved playback type"), PlaybackTypeToString(Result.PlaybackType), PlaybackTypeToString(ExpectedPlaybackType));
		Test.TestTrue(FString::Printf(TEXT("Has reason %s"), LexToString(ExpectedReason)), Result.HasReason(ExpectedReason));
		Test.TestEqual(TEXT("Playback type stored on the system"), PlaybackTypeToString(System->GetPlaybackType()), PlaybackTypeToString(ExpectedPlaybackType));
		return !Test.HasAnyErrors();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraPlaybackTypeLightweightOneShotTest, "Niagara.PlaybackType.LightweightOneShot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraPlaybackTypeLightweightOneShotTest::RunTest(const FString& Parameters)
{
	return NiagaraSystemPlaybackTypeTests::TestTemplate(*this, TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurstLightweight.DirectionalBurstLightweight"), ENiagaraEmitterMode::Stateless, ENiagaraSystemPlaybackType::OneShot, ENiagaraPlaybackTypeReasonCode::EmitterFinite);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraPlaybackTypeLightweightLoopingTest, "Niagara.PlaybackType.LightweightLooping", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraPlaybackTypeLightweightLoopingTest::RunTest(const FString& Parameters)
{
	return NiagaraSystemPlaybackTypeTests::TestTemplate(*this, TEXT("/Niagara/DefaultAssets/Templates/Systems/FountainLightweight.FountainLightweight"), ENiagaraEmitterMode::Stateless, ENiagaraSystemPlaybackType::Continuous, ENiagaraPlaybackTypeReasonCode::EmitterInfiniteLoop);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraPlaybackTypeStandardOneShotTest, "Niagara.PlaybackType.StandardOneShot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraPlaybackTypeStandardOneShotTest::RunTest(const FString& Parameters)
{
	return NiagaraSystemPlaybackTypeTests::TestTemplate(*this, TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurst.DirectionalBurst"), ENiagaraEmitterMode::Standard, ENiagaraSystemPlaybackType::OneShot, ENiagaraPlaybackTypeReasonCode::SystemStateFinite);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraPlaybackTypeStandardLoopingTest, "Niagara.PlaybackType.StandardLooping", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraPlaybackTypeStandardLoopingTest::RunTest(const FString& Parameters)
{
	return NiagaraSystemPlaybackTypeTests::TestTemplate(*this, TEXT("/Niagara/DefaultAssets/Templates/Systems/AttributeReaderTrails.AttributeReaderTrails"), ENiagaraEmitterMode::Standard, ENiagaraSystemPlaybackType::Continuous, ENiagaraPlaybackTypeReasonCode::EmitterFollowsEndlessSystem);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraPlaybackTypeEmitterOutlivesSystemTest, "Niagara.PlaybackType.EmitterOutlivesSystem", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraPlaybackTypeEmitterOutlivesSystemTest::RunTest(const FString& Parameters)
{
	return NiagaraSystemPlaybackTypeTests::TestTemplate(*this, TEXT("/Niagara/VectorFields/VectorFieldVisualizationSystem.VectorFieldVisualizationSystem"), ENiagaraEmitterMode::Standard, ENiagaraSystemPlaybackType::Continuous, ENiagaraPlaybackTypeReasonCode::EmitterOutlivesSystem);
}

#endif
