// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Models/SubmitToolUserPrefs.h"

GROUP_TEST_CASE("UserPrefsTest", "SubmitTool::FSubmitToolUserPrefs::Initialize::RenamedPropertyKeepsSavedValue", "[SubmitTool][SubmitToolCore][FSubmitToolUserPrefs]")
{
	const FString FilePath = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("SubmitToolPrefsTest"), TEXT(".ini"));
	{
		TUniquePtr<FArchive> Writer(IFileManager::Get().CreateFileWriter(*FilePath));
		REQUIRE(Writer.IsValid());
		FString SavedText = TEXT("(bOpenTrackCL=True)");
		*Writer << SavedText;
	}

	{
		TUniquePtr<FSubmitToolUserPrefs> Prefs = FSubmitToolUserPrefs::Initialize(FilePath);
		CHECK_EQUALS(TEXT("A value saved under bOpenTrackCL loads into bOpenRobomergeTrackCL"), Prefs->bOpenRobomergeTrackCL, true);
	}

	IFileManager::Get().Delete(*FilePath);
}

GROUP_TEST_CASE("UserPrefsTest", "SubmitTool::FSubmitToolUserPrefsRegistry::FindInfo::MacroRegistersInfo", "[SubmitTool][SubmitToolCore][FSubmitToolUserPrefs]")
{
	const UScriptStruct* Struct = FSubmitToolUserPrefs::StaticStruct();
	const FProperty* Property = Struct->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FSubmitToolUserPrefs, bCloseOnSubmit));
	REQUIRE(Property != nullptr);

	const FSubmitToolUserPrefInfo* Info = FSubmitToolUserPrefsRegistry::FindInfo(Struct, Property);
	REQUIRE(Info != nullptr);
	CHECK_EQUALS(TEXT("The category comes from SUBMITTOOL_USERPREF_INFO"), FString(Info->Category), FString(TEXT("Submit")));
}

#endif
