// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosVDToolset.h"
#include "ChaosVDToolsetShared.h"
#include "ChaosVisualDebugger/ChaosVisualDebuggerTrace.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDDumpFileConfinedTest, "ChaosVDToolset.Review.DumpFileConfined",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChaosVDDumpFileConfinedTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset::Private;

	const FString DumpDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ChaosVDToolset/Dumps"));

	FString Path;
	FString Error;
	TestTrue(TEXT("a plain name resolves"), ResolveDumpFile(TEXT("vault_rows"), Path, Error));
	TestEqual(TEXT("it goes to the dump directory, as JSON"), Path, DumpDirectory / TEXT("vault_rows.json"));

	TestTrue(TEXT("a name with the extension keeps it"), ResolveDumpFile(TEXT("contacts.json"), Path, Error));
	TestEqual(TEXT("no double extension"), Path, DumpDirectory / TEXT("contacts.json"));

	TestFalse(TEXT("an absolute path is refused"), ResolveDumpFile(TEXT("C:/Windows/win.ini"), Path, Error));
	TestTrue(TEXT("the error names the dump directory"), Error.Contains(TEXT("ChaosVDToolset")));
	TestFalse(TEXT("a parent reference is refused"), ResolveDumpFile(TEXT("../Config/DefaultEngine"), Path, Error));
	TestFalse(TEXT("a bare parent reference is refused"), ResolveDumpFile(TEXT(".."), Path, Error));
	TestFalse(TEXT("a sub directory is refused"), ResolveDumpFile(TEXT("sub/rows"), Path, Error));
	TestFalse(TEXT("a backslash is refused"), ResolveDumpFile(TEXT("sub\\rows"), Path, Error));
	TestFalse(TEXT("a drive name is refused"), ResolveDumpFile(TEXT("C:rows"), Path, Error));
	TestFalse(TEXT("an empty name is refused"), ResolveDumpFile(TEXT(""), Path, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDRecordingPathTest, "ChaosVDToolset.Review.RecordingPath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChaosVDRecordingPathTest::RunTest(const FString& Parameters)
{
	auto Parse = [](const FString& Json)
	{
		TSharedPtr<FJsonObject> Object;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
		return Object;
	};

	const FString Saved = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	// Record commands refuse paths with spaces or commas, so the accepted case needs a workspace path without them.
	if (!Saved.Contains(TEXT(" ")) && !Saved.Contains(TEXT(",")))
	{
		const TSharedPtr<FJsonObject> Valid = Parse(UChaosVDToolset::CvdGetRecordCommands(TEXT("Client"), {}, Saved / TEXT("Profiling/rec_test.utrace")));
		TestFalse(TEXT("a .utrace path is accepted"), Valid->HasField(TEXT("Error")));
	}

	const TSharedPtr<FJsonObject> NotTrace = Parse(UChaosVDToolset::CvdGetRecordCommands(TEXT("Client"), {}, Saved / TEXT("Config/notes.txt")));
	TestTrue(TEXT("a file that is not a .utrace is refused"), NotTrace->HasField(TEXT("Error")) && NotTrace->GetStringField(TEXT("Error")).Contains(TEXT(".utrace")));

	const TSharedPtr<FJsonObject> BadName = Parse(UChaosVDToolset::CvdGetRecordCommands(TEXT("Client"), {}, Saved / TEXT("Profiling/bad|name.utrace")));
	TestTrue(TEXT("an invalid file name is refused"), BadName->HasField(TEXT("Error")));

	// A running recording is refused before the path is checked, so the path check needs none running.
	if (FChaosVisualDebuggerTrace::IsTracing())
	{
		AddInfo(TEXT("Start recording path check skipped: a CVD recording is active."));
		return true;
	}
	const TSharedPtr<FJsonObject> StartNotTrace = Parse(UChaosVDToolset::CvdStartRecording({}, Saved / TEXT("ChaosVDToolset/Tests/notes.txt")));
	if (!TestTrue(TEXT("start recording refuses a file that is not a .utrace"), StartNotTrace->GetStringField(TEXT("Error")).Contains(TEXT(".utrace"))))
	{
		UChaosVDToolset::CvdStopRecording();
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
