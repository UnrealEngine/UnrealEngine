// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "DNA3Asset.h"
#include "DNA3Image.h"
#include "RL5AuthoredRig.h"

#include "CoreMinimal.h"
#include "Async/Async.h"
#include "Async/Future.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::RL5Module::ResourceSizeTests
{
	using namespace UE::RL5Module::Tests;

	// An asset holding the whole image of an authored rig; null where the import refuses it.
	inline UDNA3Asset* MakeWholeAsset(FAutomationTestBase& Test)
	{
		const FAuthoredRig Authored = AuthorRig(Test, 1u);
		if (!Authored.Image.IsValid())
		{
			return nullptr;
		}
		UDNA3Asset* Asset = NewObject<UDNA3Asset>(GetTransientPackage(), NAME_None, RF_Transient);
		return Asset->Import(Authored.Image.ToSharedRef()) ? Asset : nullptr;
	}

	inline SIZE_T ResourceSizeOf(UDNA3Asset& Asset)
	{
		FResourceSizeEx Size(EResourceSizeMode::Exclusive);
		Asset.GetResourceSizeEx(Size);
		return Size.GetTotalMemoryBytes();
	}

	// What UDNA3Asset's Super adds, read on the calling thread.
	inline SIZE_T UObjectResourceSizeOf(UDNA3Asset& Asset)
	{
		FResourceSizeEx Size(EResourceSizeMode::Exclusive);
		Asset.UObject::GetResourceSizeEx(Size);
		return Size.GetTotalMemoryBytes();
	}

	// The asset's resource size as a thread of its own reads it, the game thread waiting; unset where that read ran on the
	// game thread.
	inline TOptional<SIZE_T> ResourceSizeOffTheGameThread(UDNA3Asset& Asset)
	{
		return Async(EAsyncExecution::Thread, [&Asset]()
		{
			return IsInGameThread() ? TOptional<SIZE_T>() : TOptional<SIZE_T>(ResourceSizeOf(Asset));
		}).Get();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDNA3AssetResourceSizeOffTheGameThread,
	"RigLogic5.DNA3.Asset.ItsResourceSizeOffTheGameThreadIsUObjectsAlone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDNA3AssetResourceSizeOffTheGameThread::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::ResourceSizeTests;

	const TStrongObjectPtr<UDNA3Asset> Asset(MakeWholeAsset(*this));
	if (!TestTrue(TEXT("an asset holds a whole image"), Asset.IsValid()))
	{
		return false;
	}
	TestTrue(TEXT("read off the game thread, its resource size is UObject's alone: none of its image is read"),
		ResourceSizeOffTheGameThread(*Asset) == TOptional<SIZE_T>(UObjectResourceSizeOf(*Asset)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDNA3AssetResourceSizeOnTheGameThread,
	"RigLogic5.DNA3.Asset.ItsResourceSizeOnTheGameThreadAddsItsWholeImagesBytes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDNA3AssetResourceSizeOnTheGameThread::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::ResourceSizeTests;

	const TStrongObjectPtr<UDNA3Asset> Asset(MakeWholeAsset(*this));
	if (!TestTrue(TEXT("an asset holds a whole image"), Asset.IsValid()))
	{
		return false;
	}
	const SIZE_T ImageBytes = static_cast<SIZE_T>(Asset->GetImage()->GetBytes().Num());
	TestEqual(TEXT("read on the game thread, its resource size is UObject's and its whole image's bytes"), ResourceSizeOf(*Asset), UObjectResourceSizeOf(*Asset) + ImageBytes);
	return true;
}

#endif
