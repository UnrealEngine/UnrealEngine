// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Cooker/DefaultCookHost.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "TestHarness.h"

namespace UE::Cook::Tests
{

// The files FindProjectPackages returns under RootDir, relative to it and sorted.
static FString FindPackagesUnder(const FString& RootDir, const TCHAR* Wildcard, bool bMapsOnly, bool bNoDeveloperPackages)
{
	FDefaultCookHost Host;
	TArray<FString> Filenames;
	Host.FindProjectPackages(Wildcard, bMapsOnly, bNoDeveloperPackages, Filenames);

	TArray<FString> Found;
	for (const FString& Filename : Filenames)
	{
		if (FPaths::IsUnderDirectory(Filename, RootDir))
		{
			Found.Add(Filename.RightChop(RootDir.Len() + 1));
		}
	}
	Found.Sort();
	return FString::Join(Found, TEXT(" "));
}

TEST_CASE("Cooker::DefaultHost::FindsThePackagesOfMountedContent", "[Cooker]")
{
	const FString RootDir = FPaths::ConvertRelativePathToFull(FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("CookerTests"), TEXT("")));
	for (const TCHAR* File : { TEXT("A.uasset"), TEXT("Sub/B.uasset"), TEXT("M.umap"), TEXT("L10N/en/A.uasset"), TEXT("Developers/Me/C.uasset"), TEXT("Notes.txt") })
	{
		REQUIRE(FFileHelper::SaveStringToFile(TEXTVIEW("x"), *(RootDir / File)));
	}
	const TCHAR* const MountPoint = TEXT("/CookerTestsFind/");
	FPackageName::RegisterMountPoint(MountPoint, RootDir + TEXT("/"));

	CHECK(FindPackagesUnder(RootDir, TEXT("*.uasset"), false, false) == TEXT("A.uasset Developers/Me/C.uasset Sub/B.uasset"));
	CHECK(FindPackagesUnder(RootDir, TEXT("*.uasset"), false, true) == TEXT("A.uasset Sub/B.uasset"));
	CHECK(FindPackagesUnder(RootDir, TEXT("*.umap"), false, false) == TEXT("M.umap"));
	CHECK(FindPackagesUnder(RootDir, TEXT("*.umap"), true, false) == TEXT("M.umap"));
	CHECK(FindPackagesUnder(RootDir, TEXT("*.uasset"), true, false).IsEmpty());

	FPackageName::UnRegisterMountPoint(MountPoint, RootDir + TEXT("/"));
	CHECK(FindPackagesUnder(RootDir, TEXT("*.uasset"), false, false).IsEmpty());
	IFileManager::Get().DeleteDirectory(*RootDir, false, true);
}

// The engine's GameMapsSettings and InputSettings name packages a runtime with Engine loads (BaseEngine.ini: the OpenWorld
// map; BaseInput.ini: the virtual joysticks). A cooker without Engine must not cook them.
TEST_CASE("Cooker::DefaultHost::NamesNoGameDefaultOrInputPackages", "[Cooker]")
{
	const ITargetPlatform* Platform = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Windows"));
	REQUIRE(Platform);

	FDefaultCookHost Host;
	TMap<FName, TArray<FName>> GameDefaultObjects;
	Host.GetGameDefaultObjects({ Platform }, GameDefaultObjects);
	CHECK(GameDefaultObjects.IsEmpty());

	TArray<FString> InputPackages;
	Host.GetInputPackages(InputPackages);
	CHECK(InputPackages.IsEmpty());
}

TEST_CASE("Cooker::DefaultHost::AssignsChunkLayersWithTheGivenFunction", "[Cooker]")
{
	FDefaultAssetRegistryGeneratorHost Host;
	int32 Layer = 0;
	Host.AssignLayerChunk(nullptr, FString(), 3, Layer);
	CHECK(Layer == 0);

	Host.SetAssignLayerChunk([](const TMap<FName, FString>*, const FString&, int32 ChunkIndex, int32& OutChunkLayer) { OutChunkLayer = ChunkIndex + 1; });
	Host.AssignLayerChunk(nullptr, FString(), 3, Layer);
	CHECK(Layer == 4);
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS
