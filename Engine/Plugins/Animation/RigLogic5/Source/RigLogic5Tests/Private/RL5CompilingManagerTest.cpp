// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "RL5Residency.h"

#include "DNA3Asset.h"
#include "DNA3Image.h"
#include "RL5AuthoredRig.h"
#include "RL5SharedRig.h"
#include "RL5SharedRigsTestSeam.h"
#include "RL5StreamedImage.h"

#include "CoreMinimal.h"
#include "AssetCompilingManager.h"
#include "Async/Async.h"
#include "Async/Future.h"
#include "Engine/Engine.h"
#include "HAL/PlatformTime.h"
#include "IAssetCompilingManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <n2io/Streaming.h>

namespace UE::RL5Module::CompilingManagerTests
{
	using namespace UE::RL5Module::Tests;
	using EStatus = n2io::ReadResult::Status;

	// The shared rigs' manager as the engine's asset compiling manager holds it; null where none is registered.
	inline IAssetCompilingManager* FindTheRigsCompilingManager()
	{
		for (IAssetCompilingManager* Each : FAssetCompilingManager::Get().GetRegisteredManagers())
		{
			if (Each->GetAssetTypeName() == FName(TEXT("RigLogic5-Rig")))
			{
				return Each;
			}
		}
		return nullptr;
	}

	// Manager's count as a thread of its own reads it, the game thread waiting; unset where that read ran on the game thread.
	inline TOptional<int32> CountOffTheGameThread(const IAssetCompilingManager* Manager)
	{
		return Async(EAsyncExecution::Thread, [Manager]()
		{
			return IsInGameThread() ? TOptional<int32>() : TOptional<int32>(Manager->GetNumRemainingAssets());
		}).Get();
	}

	// The subsystem's hold of the module's compiling manager let go of for the scope, as Deinitialize lets go of it, and
	// taken again at the scope's end, as Initialize takes it.
	class FCompilingManagerLetGo
	{
	public:
		explicit FCompilingManagerLetGo(URL5SharedRigs& InRigs)
			: Rigs(InRigs)
		{
			FRL5SharedRigsTestSeam::LetGoOfCompilingManager(Rigs);
		}
		~FCompilingManagerLetGo()
		{
			FRL5SharedRigsTestSeam::TakeCompilingManager(Rigs);
		}
		FCompilingManagerLetGo(const FCompilingManagerLetGo&) = delete;
		FCompilingManagerLetGo& operator=(const FCompilingManagerLetGo&) = delete;

	private:
		URL5SharedRigs& Rigs;
	};

	// A first use of an image streamed from a held source, launched by a frame's end, which records it: one rig counted as
	// being made on the game thread and off it. The reads are released at the end of this object.
	class FFirstUseHeld
	{
	public:
		FFirstUseHeld() = default;
		FFirstUseHeld(const FFirstUseHeld&) = delete;
		FFirstUseHeld& operator=(const FFirstUseHeld&) = delete;
		~FFirstUseHeld()
		{
			if (Held != nullptr)
			{
				Held->Release([](int32) { return EStatus::Done; });
			}
		}

		bool Hold(FAutomationTestBase& Test, URL5SharedRigs& Rigs)
		{
			const FAuthoredRig Authored = AuthorRig(Test, 1u);
			if (!Authored.Image.IsValid())
			{
				return false;
			}
			Bytes = TArray<uint8>(Authored.Image->GetBytes());
			Asset.Reset(MakeHeldAsset(Authored.Image.ToSharedRef(), Bytes, Held));
			Residency = Asset.IsValid() ? Rigs.GetResidency(*Asset) : nullptr;
			if (!Residency.IsValid())
			{
				return false;
			}
			Residency->KeepAlive(FRL5MeshLOD{0});
			FRL5SharedRigsTestSeam::AdvanceFrameEnd(Rigs, FPlatformTime::Seconds());
			return Residency->HasFirstUseInFlight() && Held->NumHeld() > 0;
		}

	private:
		TArray<uint8> Bytes;
		FHeldByteSource* Held = nullptr;
		TStrongObjectPtr<UDNA3Asset> Asset;
		TSharedPtr<FRL5Residency> Residency;
	};

	// A first use of a whole image ended on its worker and not taken: the state a finish or a pump takes and a shutdown
	// waits for.
	struct FFirstUseEnded
	{
		bool End(FAutomationTestBase& Test, URL5SharedRigs& Rigs)
		{
			const FAuthoredRig Authored = AuthorRig(Test, 1u);
			if (!Authored.Image.IsValid())
			{
				return false;
			}
			Asset.Reset(NewObject<UDNA3Asset>(GetTransientPackage(), NAME_None, RF_Transient));
			Residency = Asset->Import(Authored.Image.ToSharedRef()) ? Rigs.GetResidency(*Asset) : nullptr;
			if (!Residency.IsValid())
			{
				return false;
			}
			Residency->KeepAlive(FRL5MeshLOD{0});
			const TSharedPtr<FRL5Residency> Ending = Residency;
			return Residency->HasFirstUseInFlight() && WaitUntil([&Ending]() { return Ending->IsTaskComplete(); });
		}

		// Still ended and untaken: a take hands the task off, and a whole image's residency launches no other.
		bool IsUntaken() const
		{
			return Residency->HasFirstUseInFlight() && Residency->IsTaskComplete();
		}

		TStrongObjectPtr<UDNA3Asset> Asset;
		TSharedPtr<FRL5Residency> Residency;
	};
}

// The engine's asset compiling manager is asked its count off the game thread (a stage monitor's frame provider): the
// rigs' count read there returns, and at each frame's end and each finish it is the count the game thread reads, a first
// use behind reads held included.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5CompilingManagerCountsFromAnyThread,
	"RigLogic5.RL5.Residency.TheAssetCompilingManagerCountsTheRigsBeingMadeFromAnyThread",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5CompilingManagerCountsFromAnyThread::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::CompilingManagerTests;

	URL5SharedRigs* Rigs = GEngine != nullptr ? GEngine->GetEngineSubsystem<URL5SharedRigs>() : nullptr;
	IAssetCompilingManager* Manager = FindTheRigsCompilingManager();
	const FAuthoredRig Authored = AuthorRig(*this, 1u);
	if (!TestNotNull(TEXT("the shared rigs"), Rigs) || !TestNotNull(TEXT("the rigs' compiling manager is registered with the engine's"), Manager) || !Authored.Image.IsValid())
	{
		return false;
	}
	Manager->FinishAllCompilation();
	const TOptional<int32> NumQuietOffTheGameThread = CountOffTheGameThread(Manager);
	TestEqual(TEXT("behind a finish, no rig is counted as being made on the game thread"), Manager->GetNumRemainingAssets(), 0);
	TestTrue(TEXT("and the count read off the game thread returns, and is that count"), NumQuietOffTheGameThread == TOptional<int32>(0));

	const TArray<uint8> Bytes(Authored.Image->GetBytes());
	FHeldByteSource* Held = nullptr;
	const TStrongObjectPtr<UDNA3Asset> Asset(MakeHeldAsset(Authored.Image.ToSharedRef(), Bytes, Held));
	const TSharedPtr<FRL5Residency> Residency = Asset.IsValid() ? Rigs->GetResidency(*Asset) : nullptr;
	if (!TestTrue(TEXT("an asset hands out the image streamed from the held source, and its residency"), Residency.IsValid()))
	{
		return false;
	}
	const double Now = FPlatformTime::Seconds();
	Residency->KeepAlive(FRL5MeshLOD{0});
	FRL5SharedRigsTestSeam::AdvanceFrameEnd(*Rigs, Now);
	if (!TestTrue(TEXT("the frame's end launches the first use behind reads the source holds"), Residency->HasFirstUseInFlight() && Held->NumHeld() > 0))
	{
		return false;
	}
	const int32 NumPending = Manager->GetNumRemainingAssets();
	const TOptional<int32> NumPendingOffTheGameThread = CountOffTheGameThread(Manager);
	TestEqual(TEXT("the first use is counted as one rig being made on the game thread"), NumPending, 1);
	TestTrue(TEXT("and the count read off the game thread behind that frame's end is that count"), NumPendingOffTheGameThread == TOptional<int32>(NumPending));

	Held->Release([](int32) { return EStatus::Done; });
	TestTrue(TEXT("the first use ends behind its reads"), WaitUntil([&Residency]() { return Residency->IsTaskComplete(); }));
	FRL5SharedRigsTestSeam::AdvanceFrameEnd(*Rigs, Now);
	Residency->WaitForTask();
	FRL5SharedRigsTestSeam::AdvanceFrameEnd(*Rigs, Now);
	const TOptional<int32> NumTakenOffTheGameThread = CountOffTheGameThread(Manager);
	TestEqual(TEXT("the frame's end takes the first use: no rig counted as being made on the game thread"), Manager->GetNumRemainingAssets(), 0);
	TestTrue(TEXT("and the count read off the game thread behind that frame's end is that count"), NumTakenOffTheGameThread == TOptional<int32>(0));
	TestTrue(TEXT("and the rig stands"), Residency->GetRig().Rig.IsValid());
	return true;
}


// The module owns the manager: Deinitialize lets go of it and the engine's asset compiling manager keeps the same object.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5CompilingManagerOutlivesTheSubsystemsHold,
	"RigLogic5.RL5.Residency.TheRigsCompilingManagerStaysRegisteredAsTheSameObjectWithTheSubsystemsHoldLetGo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5CompilingManagerOutlivesTheSubsystemsHold::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::CompilingManagerTests;

	URL5SharedRigs* Rigs = GEngine != nullptr ? GEngine->GetEngineSubsystem<URL5SharedRigs>() : nullptr;
	IAssetCompilingManager* Manager = FindTheRigsCompilingManager();
	if (!TestNotNull(TEXT("the shared rigs"), Rigs) || !TestNotNull(TEXT("the rigs' compiling manager is registered with the engine's"), Manager))
	{
		return false;
	}
	const FCompilingManagerLetGo LetGo(*Rigs);
	TestTrue(TEXT("with the subsystem's hold let go, the engine's asset compiling manager holds the same rigs' manager"), FindTheRigsCompilingManager() == Manager);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5CompilingManagerLetGoCountsNoRigOnTheGameThread,
	"RigLogic5.RL5.Residency.WithTheSubsystemsHoldLetGoTheRigsCompilingManagerCountsNoRigOnTheGameThread",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5CompilingManagerLetGoCountsNoRigOnTheGameThread::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::CompilingManagerTests;

	URL5SharedRigs* Rigs = GEngine != nullptr ? GEngine->GetEngineSubsystem<URL5SharedRigs>() : nullptr;
	IAssetCompilingManager* Manager = FindTheRigsCompilingManager();
	if (!TestNotNull(TEXT("the shared rigs"), Rigs) || !TestNotNull(TEXT("the rigs' compiling manager is registered with the engine's"), Manager))
	{
		return false;
	}
	FFirstUseHeld On;
	if (!TestTrue(TEXT("a frame's end launches a first use behind held reads"), On.Hold(*this, *Rigs))
		|| !TestEqual(TEXT("which the game thread counts as one rig being made"), Manager->GetNumRemainingAssets(), 1))
	{
		return false;
	}
	const FCompilingManagerLetGo LetGo(*Rigs);
	TestEqual(TEXT("with the subsystem's hold let go, the game thread counts no rig being made"), Manager->GetNumRemainingAssets(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5CompilingManagerLetGoCountsNoRigOffTheGameThread,
	"RigLogic5.RL5.Residency.WithTheSubsystemsHoldLetGoTheRigsCompilingManagerCountsNoRigOffTheGameThread",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5CompilingManagerLetGoCountsNoRigOffTheGameThread::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::CompilingManagerTests;

	URL5SharedRigs* Rigs = GEngine != nullptr ? GEngine->GetEngineSubsystem<URL5SharedRigs>() : nullptr;
	IAssetCompilingManager* Manager = FindTheRigsCompilingManager();
	if (!TestNotNull(TEXT("the shared rigs"), Rigs) || !TestNotNull(TEXT("the rigs' compiling manager is registered with the engine's"), Manager))
	{
		return false;
	}
	FFirstUseHeld On;
	if (!TestTrue(TEXT("a frame's end launches a first use behind held reads"), On.Hold(*this, *Rigs))
		|| !TestTrue(TEXT("and records it: a thread of its own reads one rig being made"), CountOffTheGameThread(Manager) == TOptional<int32>(1)))
	{
		return false;
	}
	const FCompilingManagerLetGo LetGo(*Rigs);
	TestTrue(TEXT("with the subsystem's hold let go, a thread of its own reads no rig being made"), CountOffTheGameThread(Manager) == TOptional<int32>(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5CompilingManagerLetGoFinishTakesNoRig,
	"RigLogic5.RL5.Residency.WithTheSubsystemsHoldLetGoTheRigsCompilingManagersFinishTakesNoRig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5CompilingManagerLetGoFinishTakesNoRig::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::CompilingManagerTests;

	URL5SharedRigs* Rigs = GEngine != nullptr ? GEngine->GetEngineSubsystem<URL5SharedRigs>() : nullptr;
	IAssetCompilingManager* Manager = FindTheRigsCompilingManager();
	if (!TestNotNull(TEXT("the shared rigs"), Rigs) || !TestNotNull(TEXT("the rigs' compiling manager is registered with the engine's"), Manager))
	{
		return false;
	}
	FFirstUseEnded On;
	if (!TestTrue(TEXT("a whole image's first use ends on its worker"), On.End(*this, *Rigs)))
	{
		return false;
	}
	const FCompilingManagerLetGo LetGo(*Rigs);
	Manager->FinishAllCompilation();
	TestTrue(TEXT("with the subsystem's hold let go, a finish leaves the first use ended and untaken"), On.IsUntaken());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5CompilingManagerLetGoPumpTakesNoRig,
	"RigLogic5.RL5.Residency.WithTheSubsystemsHoldLetGoAPumpOfTheEnginesAssetCompilingManagerTakesNoRig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5CompilingManagerLetGoPumpTakesNoRig::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::CompilingManagerTests;

	URL5SharedRigs* Rigs = GEngine != nullptr ? GEngine->GetEngineSubsystem<URL5SharedRigs>() : nullptr;
	if (!TestNotNull(TEXT("the shared rigs"), Rigs) || !TestNotNull(TEXT("the rigs' compiling manager is registered with the engine's"), FindTheRigsCompilingManager()))
	{
		return false;
	}
	FFirstUseEnded On;
	if (!TestTrue(TEXT("a whole image's first use ends on its worker"), On.End(*this, *Rigs)))
	{
		return false;
	}
	const FCompilingManagerLetGo LetGo(*Rigs);
	FAssetCompilingManager::Get().ProcessAsyncTasks(true);
	TestTrue(TEXT("with the subsystem's hold let go, a pump leaves the first use ended and untaken"), On.IsUntaken());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5CompilingManagerLetGoShutdownWaitsForNoTask,
	"RigLogic5.RL5.Residency.WithTheSubsystemsHoldLetGoTheRigsCompilingManagersShutdownWaitsForNoTask",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5CompilingManagerLetGoShutdownWaitsForNoTask::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::CompilingManagerTests;

	URL5SharedRigs* Rigs = GEngine != nullptr ? GEngine->GetEngineSubsystem<URL5SharedRigs>() : nullptr;
	IAssetCompilingManager* Manager = FindTheRigsCompilingManager();
	if (!TestNotNull(TEXT("the shared rigs"), Rigs) || !TestNotNull(TEXT("the rigs' compiling manager is registered with the engine's"), Manager))
	{
		return false;
	}
	FFirstUseEnded On;
	if (!TestTrue(TEXT("a whole image's first use ends on its worker"), On.End(*this, *Rigs)))
	{
		return false;
	}
	const uint32 NumWaits = FRL5SharedRigsTestSeam::GetNumTaskWaitsOnTheGameThread(*On.Residency);
	const FCompilingManagerLetGo LetGo(*Rigs);
	Manager->Shutdown();
	TestEqual(TEXT("with the subsystem's hold let go, a shutdown waits for no residency's task"), FRL5SharedRigsTestSeam::GetNumTaskWaitsOnTheGameThread(*On.Residency), NumWaits);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5CompilingManagerTakenAgainCountsTheRigs,
	"RigLogic5.RL5.Residency.WithTheSubsystemsHoldTakenAgainTheRigsCompilingManagerCountsTheRigsAsBefore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5CompilingManagerTakenAgainCountsTheRigs::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::CompilingManagerTests;

	URL5SharedRigs* Rigs = GEngine != nullptr ? GEngine->GetEngineSubsystem<URL5SharedRigs>() : nullptr;
	IAssetCompilingManager* Manager = FindTheRigsCompilingManager();
	if (!TestNotNull(TEXT("the shared rigs"), Rigs) || !TestNotNull(TEXT("the rigs' compiling manager is registered with the engine's"), Manager))
	{
		return false;
	}
	FFirstUseHeld On;
	if (!TestTrue(TEXT("a frame's end launches a first use behind held reads"), On.Hold(*this, *Rigs)))
	{
		return false;
	}
	{
		const FCompilingManagerLetGo LetGo(*Rigs);
	}
	TestEqual(TEXT("with the subsystem's hold taken again, the game thread counts the first use as one rig being made"), Manager->GetNumRemainingAssets(), 1);
	return true;
}

#endif
