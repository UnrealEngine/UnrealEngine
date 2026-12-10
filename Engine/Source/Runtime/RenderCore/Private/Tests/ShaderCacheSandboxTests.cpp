// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "BuildSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "ShaderCacheSandbox.h"

// The decision is made once per process, so each run checks the one decision of its process. Run it with
// -dpcvars=r.Shaders.CacheSandbox=0, =1, or without the variable, in a build with and without local edits to
// shader-affecting code, to cover every case.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShaderCacheSandboxDecisionTest, "System.RenderCore.ShaderCacheSandbox.Decision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::EngineFilter)

bool FShaderCacheSandboxDecisionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Shaders::Internal;
	using UE::DerivedData::ECachePolicy;
	using UE::DerivedData::FCacheBucket;

	const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shaders.CacheSandbox"));
	if (!TestNotNull(TEXT("r.Shaders.CacheSandbox is registered"), CVar))
	{
		return false;
	}

	const int32 Override = CVar->GetInt();
	const bool bDetected = BuildSettings::IsFileSetLocallyModified(ShaderCacheCodeGroup);
	const bool bActive = IsCacheSandboxingActive();
	const EConsoleVariableFlags SetBy = static_cast<EConsoleVariableFlags>(CVar->GetFlags() & ECVF_SetByMask);
	AddInfo(FString::Printf(TEXT("r.Shaders.CacheSandbox = %d (set by %s), local edits to shader-affecting code %s, sandboxing %s."),
		Override, GetConsoleVariableSetByName(SetBy), bDetected ? TEXT("detected") : TEXT("not detected"),
		bActive ? TEXT("active") : TEXT("disabled")));

	// The variable's final value, from the ini files or the command line, decides; the decision is cached on first use,
	// so it must not be used before those values are applied.
	const bool bExpectedActive = Override >= 0 ? Override != 0 : bDetected;
	TestEqual(TEXT("The sandboxing decision follows r.Shaders.CacheSandbox as set from the ini files or the command line"),
		bActive, bExpectedActive);

	const ECachePolicy Policy = ApplyCachePolicy(ECachePolicy::Default);
	TestEqual(TEXT("The cache policy keeps its remote bits exactly when sandboxing is disabled"),
		EnumHasAnyFlags(Policy, ECachePolicy::QueryRemote | ECachePolicy::StoreRemote), !bActive);
	TestEqual(TEXT("The cache policy is unchanged when sandboxing is disabled"), Policy == ECachePolicy::Default, !bActive);

	const FAnsiStringView Suffix = GetCacheBucketSuffix();
	TestEqual(TEXT("The bucket suffix is empty exactly when sandboxing is disabled"), Suffix.IsEmpty(), !bActive);
	const FCacheBucket Bucket = MakeCacheBucket(UTF8TEXTVIEW("ShaderCacheSandboxTest"));
	TestEqual(TEXT("The bucket name is the base name exactly when sandboxing is disabled"),
		Bucket == FCacheBucket(UTF8TEXTVIEW("ShaderCacheSandboxTest")), !bActive || Suffix.IsEmpty());
	return true;
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
