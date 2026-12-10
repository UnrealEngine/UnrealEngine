// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreGlobals.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * Verifies the cook-on-the-fly package-existence contract (UE-309330): under
 * IsRunningCookOnTheFly(), FPackageName::DoesPackageExist returns true iff the session can
 * provide the package - it is (a) in the server's announced on-disk set, (b) already cooked
 * this session, or (c) a server-side generated package (e.g. a compiled Verse package) - and
 * returns false for names unknown to the session.
 *
 * Skips cleanly when not running cook-on-the-fly. Intended to run inside a COTF game client,
 * e.g. via the UE.CookOnTheFlyPackageExistence Gauntlet node.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookOnTheFlyPackageExistenceTest,
	TEXT("System.Engine.Loading.CookOnTheFly.PackageExistence"),
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCookOnTheFlyPackageExistenceTest::RunTest(const FString& Parameters)
{
	if (!IsRunningCookOnTheFly())
	{
		AddInfo(TEXT("Not running cook-on-the-fly - skipping"));
		return true;
	}

	// (a) On-disk engine content packages a game client does not need at boot - exercises the
	// announced on-disk set rather than the cooked-entry path (still true if something did load
	// them, since cooked packages must also answer true).
	const TCHAR* OnDiskPackageNames[] =
	{
		TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly"),
		TEXT("/Engine/EngineMaterials/WorldGridMaterial")
	};
	for (const TCHAR* OnDiskPackageName : OnDiskPackageNames)
	{
		TestTrue(FString::Printf(TEXT("On-disk package '%s' must exist under cook-on-the-fly"), OnDiskPackageName),
			FPackageName::DoesPackageExist(OnDiskPackageName));
	}

	// (b) A package already cooked this session: any loaded cooked content package qualifies.
	{
		FName CookedPackageName;
		ForEachObjectOfClass(UPackage::StaticClass(), [&CookedPackageName](UObject* Object)
		{
			if (!CookedPackageName.IsNone())
			{
				return;
			}
			const UPackage* Package = static_cast<const UPackage*>(Object);
			TStringBuilder<FName::StringBufferSize> PackageNameStr;
			Package->GetFName().ToString(PackageNameStr);
			if (Package->HasAnyPackageFlags(PKG_Cooked)
				&& FPackageName::IsValidLongPackageName(PackageNameStr)
				&& !FPackageName::IsScriptPackage(PackageNameStr)
				&& !FPackageName::IsMemoryPackage(PackageNameStr)
				&& !FPackageName::IsVersePackage(PackageNameStr))
			{
				CookedPackageName = Package->GetFName();
			}
		}, false /* bIncludeDerivedClasses */);

		if (TestTrue(TEXT("A cook-on-the-fly client must have loaded at least one cooked package"), !CookedPackageName.IsNone()))
		{
			TestTrue(FString::Printf(TEXT("Cooked package '%s' must exist under cook-on-the-fly"), *CookedPackageName.ToString()),
				FPackageName::DoesPackageExist(CookedPackageName.ToString()));
		}
	}

	// (c) Generated packages: compiled Verse packages exist only in memory on the cook server and
	// reach the client through the generated-package registration. No Verse packages loaded means
	// a non-Verse project (e.g. Lyra) - covered by (a)/(b)/(d) there.
	{
		TArray<FName> VersePackageNames;
		ForEachObjectOfClass(UPackage::StaticClass(), [&VersePackageNames](UObject* Object)
		{
			TStringBuilder<FName::StringBufferSize> PackageNameStr;
			Object->GetFName().ToString(PackageNameStr);
			if (FPackageName::IsVersePackage(PackageNameStr) && FPackageName::IsValidLongPackageName(PackageNameStr))
			{
				VersePackageNames.Add(Object->GetFName());
			}
		}, false /* bIncludeDerivedClasses */);

		if (VersePackageNames.IsEmpty())
		{
			AddInfo(TEXT("No Verse packages loaded - skipping the generated-package case"));
		}
		else
		{
			constexpr int32 MaxVersePackagesToTest = 5;
			for (int32 Index = 0; Index < FMath::Min(VersePackageNames.Num(), MaxVersePackagesToTest); ++Index)
			{
				TestTrue(FString::Printf(TEXT("Generated Verse package '%s' must exist under cook-on-the-fly"), *VersePackageNames[Index].ToString()),
					FPackageName::DoesPackageExist(VersePackageNames[Index].ToString()));
			}
		}
	}

	// (d) A name the session cannot provide must answer a definitive false. That is only
	// guaranteed once the on-disk package-list handshake has succeeded: if GetAllOnDiskPackages
	// failed, the store deliberately degrades to pessimistically-true for unknown names (and
	// logs an Error at connect, which fails the run on its own). A failure here is therefore a
	// real degradation of existence answers, not test noise - the message names that root cause.
	{
		const FString BogusPackageName = TEXT("/Engine/CookOnTheFlyPackageExistenceTest/ThisPackageDoesNotExist");
		TestFalse(FString::Printf(TEXT("Unknown package '%s' must not exist (true means existence answers are ")
			TEXT("degraded to pessimistically-true - did the GetAllOnDiskPackages handshake fail?)"), *BogusPackageName),
			FPackageName::DoesPackageExist(BogusPackageName));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
