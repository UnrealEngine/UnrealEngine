// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationProjectInfo.h"

#include "Misc/Paths.h"
#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

namespace
{
	FProjectImportExportInfo MakeInfo()
	{
		FProjectImportExportInfo Info;
		Info.DestinationPath = TEXT("Content/Localization/Game");
		Info.PortableObjectName = TEXT("Game.po");
		Info.NativeCulture = TEXT("en");
		Info.CulturesToGenerate = { TEXT("en"), TEXT("fr"), TEXT("ja") };
		return Info;
	}
}

TEST_CASE("System::Localization::Pipeline::PortableObjectPaths::Layout", "[LocalizationPipeline]")
{
	const FString Root = TEXT("C:/Workspace/MyProject");

	SECTION("A culture directory layout puts the culture before the file")
	{
		const FProjectImportExportInfo Info = MakeInfo();

		CHECK(Info.GetPortableObjectFilePath(Root, TEXT("fr"))
			== TEXT("C:/Workspace/MyProject/Content/Localization/Game/fr/Game.po"));
	}

	SECTION("Without a culture directory every culture shares one path")
	{
		FProjectImportExportInfo Info = MakeInfo();
		Info.bUseCultureDirectory = false;

		CHECK(Info.GetPortableObjectFilePath(Root, TEXT("fr"))
			== TEXT("C:/Workspace/MyProject/Content/Localization/Game/Game.po"));
	}

	SECTION("A split platform goes under the platform folder, before the culture")
	{
		const FProjectImportExportInfo Info = MakeInfo();

		const FString Expected = FString::Printf(TEXT("C:/Workspace/MyProject/Content/Localization/Game/%ls/PS5/fr/Game.po"),
			*FPaths::GetPlatformLocalizationFolderName());

		CHECK(Info.GetPortableObjectFilePath(Root, TEXT("fr"), TEXT("PS5")) == Expected);
	}
}

TEST_CASE("System::Localization::Pipeline::PortableObjectPaths::Enumeration", "[LocalizationPipeline]")
{
	const FString Root = TEXT("C:/Workspace/MyProject");

	SECTION("The native culture is left out, because it is the source rather than a translation")
	{
		const FProjectImportExportInfo Info = MakeInfo();

		const TArray<FString> Paths = Info.EnumerateTranslatedPortableObjectFilePaths(Root);

		CHECK(Paths.Num() == 2);
		CHECK(Paths.Contains(Info.GetPortableObjectFilePath(Root, TEXT("fr"))));
		CHECK(Paths.Contains(Info.GetPortableObjectFilePath(Root, TEXT("ja"))));
		CHECK_FALSE(Paths.Contains(Info.GetPortableObjectFilePath(Root, TEXT("en"))));
	}

	SECTION("Every split platform adds a path per translated culture")
	{
		FProjectImportExportInfo Info = MakeInfo();
		Info.SplitPlatformNames = { TEXT("PS5"), TEXT("XSX") };

		const TArray<FString> Paths = Info.EnumerateTranslatedPortableObjectFilePaths(Root);

		// 2 translated cultures, each with its own file plus one per split platform.
		CHECK(Paths.Num() == 6);
		CHECK(Paths.Contains(Info.GetPortableObjectFilePath(Root, TEXT("ja"), TEXT("XSX"))));
	}

	SECTION("A target with only its native culture has nothing to fetch")
	{
		FProjectImportExportInfo Info = MakeInfo();
		Info.CulturesToGenerate = { TEXT("en") };

		CHECK(Info.EnumerateTranslatedPortableObjectFilePaths(Root).IsEmpty());
	}
}

}
