// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/IConsoleManager.h"
#include "MeshPassProcessor.h"
#include "Misc/AutomationTest.h"
#include "OIT/AVBOIT.h"
#include "RenderingThread.h"
#include "TranslucentPassResource.h"
#include "TranslucentRendering.h"

static int32 CountCachedTranslucencyMeshPasses()
{
	int32 NumCachedPasses = 0;
	for (int32 TranslucencyPass = 0; TranslucencyPass < ETranslucencyPass::TPT_MAX; ++TranslucencyPass)
	{
		const EMeshPass::Type MeshPass = TranslucencyPassToMeshPass(ETranslucencyPass::Type(TranslucencyPass));
		if (EnumHasAnyFlags(FPassProcessorManager::GetPassFlags(EShadingPath::Deferred, MeshPass), EMeshPassFlags::CachedMeshCommands))
		{
			++NumCachedPasses;
		}
	}
	return NumCachedPasses;
}

static bool IsTranslucencyMeshDrawCommandMergingAllowedOnRenderThread()
{
	bool bMergingAllowed = false;
	ENQUEUE_RENDER_COMMAND(QueryTranslucencyMeshDrawCommandMerging)(
		[&bMergingAllowed](FRHICommandListImmediate& RHICmdList)
		{
			bMergingAllowed = AllowTranslucencyMeshDrawCommandMerging();
		});
	FlushRenderingCommands();
	return bMergingAllowed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTranslucencyCachedMeshDrawCommandsTest,
	"System.Renderer.Translucency.CachedMeshDrawCommands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTranslucencyCachedMeshDrawCommandsTest::RunTest(const FString& Parameters)
{
	bool bIsTranslucencyMeshPass[EMeshPass::Num] = {};
	for (int32 TranslucencyPass = 0; TranslucencyPass < ETranslucencyPass::TPT_MAX; ++TranslucencyPass)
	{
		bIsTranslucencyMeshPass[TranslucencyPassToMeshPass(ETranslucencyPass::Type(TranslucencyPass))] = true;
	}
	for (int32 PassIndex = 0; PassIndex < EMeshPass::Num; ++PassIndex)
	{
		const EMeshPass::Type MeshPass = EMeshPass::Type(PassIndex);
		TestEqual(FString::Printf(TEXT("IsTranslucencyMeshPass(%s)"), GetMeshPassName(MeshPass)), IsTranslucencyMeshPass(MeshPass), bIsTranslucencyMeshPass[PassIndex]);
	}
	TestFalse(TEXT("IsTranslucencyMeshPass(EMeshPass::Num)"), IsTranslucencyMeshPass(EMeshPass::Num));

	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Translucency.CachedMeshDrawCommands"));
	if (!TestNotNull(TEXT("r.Translucency.CachedMeshDrawCommands exists"), CVar))
	{
		return false;
	}

	// The test must leave both the value and the set-by priority as it found them, or scalability, device profiles and
	// ini files stop controlling the cvar. Tagged SetByTemp writes are unset afterwards, which restores both. Only the
	// interactive console outranks SetByTemp, so a value set from there is overwritten at console priority and written back.
	const int32 OriginalValue = CVar->GetInt();
	const EConsoleVariableFlags OriginalSetBy = EConsoleVariableFlags(CVar->GetFlags() & ECVF_SetByMask);
	const bool bOverrideConsole = OriginalSetBy > ECVF_SetByTemp;
	const FName OverrideTag(TEXT("TranslucencyCachedMeshDrawCommandsTest"));

	auto SetCVar = [this, CVar, OriginalSetBy, bOverrideConsole, OverrideTag](int32 Value)
	{
		if (bOverrideConsole)
		{
			CVar->Set(Value, OriginalSetBy);
		}
		else
		{
			CVar->Set(Value, ECVF_SetByTemp, OverrideTag);
		}
		IConsoleManager::Get().CallAllConsoleVariableSinks();
		TestEqual(FString::Printf(TEXT("r.Translucency.CachedMeshDrawCommands accepted %d"), Value), CVar->GetInt(), Value);
	};

	auto RestoreCVar = [this, CVar, OriginalValue, OriginalSetBy, bOverrideConsole, OverrideTag]()
	{
		if (bOverrideConsole)
		{
			CVar->Set(OriginalValue, OriginalSetBy);
		}
		else
		{
			CVar->Unset(ECVF_SetByTemp, OverrideTag);
		}
		IConsoleManager::Get().CallAllConsoleVariableSinks();
		TestEqual(TEXT("r.Translucency.CachedMeshDrawCommands value restored"), CVar->GetInt(), OriginalValue);
		TestTrue(TEXT("r.Translucency.CachedMeshDrawCommands set-by priority restored"), (CVar->GetFlags() & ECVF_SetByMask) == OriginalSetBy);
	};

	if (AVBOIT::IsNonNaniteTranslucencyEnabled())
	{
		// The cvar is ignored: nothing is cached, and mode 1 keeps the default merging.
		// The sink warns once per conflict, so the warning may already have been logged before this test (startup, earlier run).
		// A negative count accepts zero or more occurrences.
		AddExpectedMessagePlain(TEXT("r.Translucency.CachedMeshDrawCommands is ignored while r.AVBOIT.NonNanite is enabled."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		SetCVar(1);
		TestEqual(TEXT("AVBOIT: mode 1 caches no translucency pass"), CountCachedTranslucencyMeshPasses(), 0);
		TestTrue(TEXT("AVBOIT: mode 1 keeps the default merging"), IsTranslucencyMeshDrawCommandMergingAllowedOnRenderThread());

		RestoreCVar();
		return true;
	}

	const int32 NumTranslucencyPasses = ETranslucencyPass::TPT_MAX;
	TestEqual(TEXT("Pass flags match the value set before the test"), CountCachedTranslucencyMeshPasses(), OriginalValue > 0 ? NumTranslucencyPasses : 0);

	SetCVar(1);
	TestEqual(TEXT("Mode 1 caches every translucency pass"), CountCachedTranslucencyMeshPasses(), NumTranslucencyPasses);
	TestTrue(TEXT("Mode 1 keeps the MainView flag"), EnumHasAnyFlags(FPassProcessorManager::GetPassFlags(EShadingPath::Deferred, EMeshPass::TranslucencyStandard), EMeshPassFlags::MainView));
	TestFalse(TEXT("Mode 1 does not merge translucency draws"), IsTranslucencyMeshDrawCommandMergingAllowedOnRenderThread());

	// Until the sink runs, a runtime r.AVBOIT.NonNanite change has reached the render thread but the mode 1 commands are still
	// cached, so they must stay unmerged. Setting it without a sink call reproduces those frames.
	IConsoleVariable* AVBOITCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AVBOIT.NonNanite"));
	if (TestNotNull(TEXT("r.AVBOIT.NonNanite exists"), AVBOITCVar))
	{
		if ((AVBOITCVar->GetFlags() & ECVF_SetByMask) <= ECVF_SetByTemp)
		{
			AVBOITCVar->Set(1, EConsoleVariableFlags(ECVF_SetByTemp | ECVF_Set_NoSinkCall_Unsafe), OverrideTag);
			TestFalse(TEXT("Mode 1 does not merge before the sink applies r.AVBOIT.NonNanite"), IsTranslucencyMeshDrawCommandMergingAllowedOnRenderThread());
			AVBOITCVar->Unset(ECVF_SetByTemp, OverrideTag);
			IConsoleManager::Get().CallAllConsoleVariableSinks();
		}
		else
		{
			AddInfo(TEXT("Skipped the pending r.AVBOIT.NonNanite check: the cvar was set from the console."));
		}
	}

	SetCVar(2);
	TestEqual(TEXT("Mode 2 caches every translucency pass"), CountCachedTranslucencyMeshPasses(), NumTranslucencyPasses);
	TestTrue(TEXT("Mode 2 caches the mobile translucency pass"), EnumHasAnyFlags(FPassProcessorManager::GetPassFlags(EShadingPath::Mobile, EMeshPass::TranslucencyStandard), EMeshPassFlags::CachedMeshCommands));
	TestTrue(TEXT("Mode 2 merges translucency draws"), IsTranslucencyMeshDrawCommandMergingAllowedOnRenderThread());

	SetCVar(0);
	TestEqual(TEXT("Mode 0 caches no translucency pass"), CountCachedTranslucencyMeshPasses(), 0);
	TestFalse(TEXT("Mode 0 caches no mobile translucency pass"), EnumHasAnyFlags(FPassProcessorManager::GetPassFlags(EShadingPath::Mobile, EMeshPass::TranslucencyStandard), EMeshPassFlags::CachedMeshCommands));
	TestTrue(TEXT("Mode 0 keeps the default merging"), IsTranslucencyMeshDrawCommandMergingAllowedOnRenderThread());

	RestoreCVar();
	TestEqual(TEXT("Pass flags follow the restored value"), CountCachedTranslucencyMeshPasses(), OriginalValue > 0 ? NumTranslucencyPasses : 0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
