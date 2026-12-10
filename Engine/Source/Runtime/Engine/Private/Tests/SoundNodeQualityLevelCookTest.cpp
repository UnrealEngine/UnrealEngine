// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Async/Async.h"
#include "Audio.h"
#include "AudioCompressionSettingsUtils.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "Misc/ScopeExit.h"
#include "Serialization/ArchiveSavePackageData.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Sound/SoundNodeDelay.h"
#include "Sound/SoundNodeQualityLevel.h"
#include "UObject/ArchiveCookContext.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <atomic>

namespace SoundNodeQualityLevelCookTest
{
	constexpr int32 NumBranches = 3;
	constexpr int32 CookedBranch = 1;
	constexpr int32 NumCookSaves = 2000;

	// Cooks one save of the node for TargetPlatform, which prunes it to the platform's quality branch.
	void CookSave(USoundNodeQualityLevel& Node, const ITargetPlatform& TargetPlatform, TArray<uint8>& OutBytes)
	{
		UPackage* Package = GetTransientPackage();
		FObjectSaveContextData SaveContextData(Package, &TargetPlatform, TEXT(""), SAVE_None);
		FObjectSavePackageSerializeContext SerializeContext(SaveContextData);
		FArchiveCookContext CookContext(Package, UE::Cook::ECookType::ByTheBook, UE::Cook::ECookingDLC::No, &TargetPlatform, nullptr);
		FArchiveSavePackageData SavePackageData(SerializeContext, &TargetPlatform, &CookContext);

		OutBytes.Reset();
		FMemoryWriter Writer(OutBytes, /*bIsPersistent*/ true);
		Writer.SetSavePackageData(&SavePackageData);
		FObjectAndNameAsStringProxyArchive Proxy(Writer, /*bInLoadIfFindFails*/ false);
		Node.Serialize(Proxy);
	}
}

// A cook save prunes a quality node's ChildNodes in place while other packages' PreSave can read the same cue on
// another thread. Readers must only ever see the full set of branches.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoundNodeQualityLevelCookRaceTest,
	"System.Engine.Audio.SoundNodeQualityLevel.CookSaveDoesNotRaceReaders",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSoundNodeQualityLevelCookRaceTest::RunTest(const FString& Parameters)
{
	using namespace SoundNodeQualityLevelCookTest;

	ITargetPlatformManagerModule* PlatformManager = GetTargetPlatformManager();
	const ITargetPlatform* TargetPlatform = PlatformManager ? PlatformManager->FindTargetPlatform(TEXT("Windows")) : nullptr;
	if (TargetPlatform == nullptr)
	{
		AddInfo(TEXT("No Windows target platform in this editor. Nothing to cook."));
		return true;
	}

	// The test project may not cook a single quality level, so set one for the duration of the test. This briefly
	// changes the live Windows cook overrides, so don't run it alongside a cook.
	const FString PlatformName = TargetPlatform->IniPlatformName();
	const FString& SectionName = FDataDrivenPlatformInfoRegistry::GetPlatformInfo(PlatformName).TargetSettingsIniSectionName;
	FConfigFile* PlatformEngineIni = FConfigCacheIni::FindPlatformConfig(TEXT("Engine"), *PlatformName);
	if (SectionName.IsEmpty() || PlatformEngineIni == nullptr)
	{
		AddInfo(TEXT("The Windows platform has no cook-override settings here. Nothing to cook."));
		return true;
	}
	FString PreviousIndex;
	const bool bHadPreviousIndex = PlatformEngineIni->GetString(*SectionName, TEXT("SoundCueCookQualityIndex"), PreviousIndex);
	ON_SCOPE_EXIT
	{
		if (bHadPreviousIndex)
		{
			PlatformEngineIni->SetString(*SectionName, TEXT("SoundCueCookQualityIndex"), *PreviousIndex);
		}
		else
		{
			PlatformEngineIni->RemoveKeyFromSection(*SectionName, TEXT("SoundCueCookQualityIndex"));
		}
		FPlatformCompressionUtilities::GetCookOverrides(*PlatformName, /*bForceRecache*/ true);
	};
	PlatformEngineIni->SetString(*SectionName, TEXT("SoundCueCookQualityIndex"), *LexToString(CookedBranch));
	const FPlatformAudioCookOverrides* CookOverrides = FPlatformCompressionUtilities::GetCookOverrides(*PlatformName, /*bForceRecache*/ true);
	UTEST_TRUE("The platform cooks one quality level", CookOverrides && CookOverrides->SoundCueCookQualityIndex == CookedBranch);

	// Branch N is a delay of N + 1 seconds, so the full node lasts NumBranches seconds and any pruned view is shorter.
	TStrongObjectPtr<USoundNodeQualityLevel> Node(NewObject<USoundNodeQualityLevel>(GetTransientPackage()));
	TArray<TStrongObjectPtr<USoundNodeDelay>> Branches;
	for (int32 Branch = 0; Branch < NumBranches; ++Branch)
	{
		USoundNodeDelay* Delay = NewObject<USoundNodeDelay>(GetTransientPackage());
		Delay->ChildNodes.SetNum(1);
		Delay->DelayMin = Delay->DelayMax = static_cast<float>(Branch + 1);
		Node->ChildNodes.Add(Delay);
		Branches.Emplace(Delay);
	}
	const float FullDuration = static_cast<float>(NumBranches);
	UTEST_EQUAL("Full duration before any cook", Node->GetDuration(), FullDuration);

	std::atomic<bool> bStop = false;
	std::atomic<int32> NumReads = 0;
	std::atomic<int32> NumPrunedReads = 0;
	TFuture<void> ReaderTask = Async(EAsyncExecution::Thread, [NodePtr = Node.Get(), &bStop, &NumReads, &NumPrunedReads]()
	{
		while (!bStop.load())
		{
			if (NodePtr->GetDuration() != static_cast<float>(NumBranches) || !NodePtr->HasDelayNode() || !NodePtr->HasResolvedWaveReferences())
			{
				++NumPrunedReads;
			}
			++NumReads;
		}
	});

	// A fresh thread may not be scheduled before the saves finish, so start them once it is reading.
	const double ReaderDeadline = FPlatformTime::Seconds() + 10.0;
	while (NumReads.load() == 0 && FPlatformTime::Seconds() < ReaderDeadline)
	{
		FPlatformProcess::Yield();
	}

	TArray<uint8> Cooked;
	{
		// Every save logs its pruning.
		const ELogVerbosity::Type PreviousVerbosity = LogAudio.GetVerbosity();
		LogAudio.SetVerbosity(ELogVerbosity::Warning);
		ON_SCOPE_EXIT { LogAudio.SetVerbosity(PreviousVerbosity); };
		for (int32 Save = 0; Save < NumCookSaves; ++Save)
		{
			CookSave(*Node, *TargetPlatform, Cooked);
		}
	}
	bStop.store(true);
	ReaderTask.Wait();

	AddInfo(FString::Printf(TEXT("%d cook saves against %d concurrent reads."), NumCookSaves, NumReads.load()));
	UTEST_TRUE("The reader ran during the saves", NumReads.load() > 0);
	UTEST_EQUAL("No read saw a pruned node", NumPrunedReads.load(), 0);
	UTEST_EQUAL("The node keeps every branch in memory", Node->ChildNodes.Num(), NumBranches);
	UTEST_EQUAL("The node is not left marked as cooked", Node->CookedQualityLevelIndex, static_cast<int32>(INDEX_NONE));

	// Loaded the way a cooked cue is, the save holds only the platform's branch.
	TStrongObjectPtr<USoundNodeQualityLevel> Loaded(NewObject<USoundNodeQualityLevel>(GetTransientPackage()));
	FMemoryReader Reader(Cooked, /*bIsPersistent*/ true);
	FObjectAndNameAsStringProxyArchive ReaderProxy(Reader, /*bInLoadIfFindFails*/ false);
	Loaded->Serialize(ReaderProxy);
	UTEST_EQUAL("The cooked node has one branch", Loaded->ChildNodes.Num(), 1);
	UTEST_TRUE("The cooked branch is the platform's", Loaded->ChildNodes[0] == Branches[CookedBranch].Get());
	UTEST_EQUAL("The cooked node records its quality level", Loaded->CookedQualityLevelIndex, CookedBranch);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
