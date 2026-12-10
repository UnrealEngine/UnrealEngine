// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/UnrealString.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Subsystems/VerseTelemetrySubsystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "VerseTelemetryFileSink.h"
#include "VerseTelemetryRecord.h"

namespace UE::VerseTelemetry::Tests
{
	struct FClosedFileEvent
	{
		FString Filename;
		FString SessionId;
	};

	FVerseTelemetryRecord MakeCounterRecord(int64 Value)
	{
		FVerseTelemetryRecord Record;
		Record.Instrument = EVerseTelemetryInstrument::Counter;
		Record.InstrumentName = TEXT("/test@example.com/Module/test_channel");
		Record.TimeUnixNano = 1700000000000000000;
		Record.Value.Emplace<int64>(Value);
		Record.ScopeKind = TEXT("global");
		Record.ServiceName = TEXT("test_service");
		Record.InstrumentationScopeName = TEXT("/UnrealEngine.com/Telemetry");
		return Record;
	}

	// A file sink writing to a uniquely named file, so earlier runs leave no backups behind, that records the files it closes
	TStrongObjectPtr<UVerseTelemetryFileSink> MakeTestFileSink(TArray<FClosedFileEvent>& OutClosedFiles, int64 MaxBytesPerSession = 0)
	{
		TStrongObjectPtr<UVerseTelemetryFileSink> Sink(NewObject<UVerseTelemetryFileSink>(GetTransientPackage()));
		Sink->Filename = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir()
			/ FString::Printf(TEXT("VerseTelemetryTest-%s.jsonl"), *FGuid::NewGuid().ToString()));
		Sink->MaxBytesPerSession = MaxBytesPerSession;
		Sink->OnFileClosed().AddLambda([&OutClosedFiles](const FString& Filename, const FString& SessionId)
		{
			OutClosedFiles.Add({ Filename, SessionId });
		});
		return Sink;
	}

	TArray<FString> LoadLines(const FString& Filename)
	{
		TArray<FString> Lines;
		FFileHelper::LoadFileToStringArray(Lines, *Filename);
		return Lines;
	}

	void DeleteClosedFiles(const TArray<FClosedFileEvent>& ClosedFiles)
	{
		for (const FClosedFileEvent& ClosedFile : ClosedFiles)
		{
			IFileManager::Get().Delete(*ClosedFile.Filename);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTelemetryFileSinkSessionsTest,
	"System.Verse.Telemetry.FileSink.Sessions",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVerseTelemetryFileSinkSessionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseTelemetry::Tests;

	TArray<FClosedFileEvent> ClosedFiles;
	TStrongObjectPtr<UVerseTelemetryFileSink> Sink = MakeTestFileSink(ClosedFiles);
	Sink->Initialize();

	Sink->EndSession();
	TestEqual(TEXT("A session that records nothing reports no file"), ClosedFiles.Num(), 0);

	Sink->BeginSession(TEXT("session-a"));
	Sink->RecordTelemetry(MakeCounterRecord(1));
	Sink->RecordTelemetry(MakeCounterRecord(2));
	TestEqual(TEXT("The file isn't reported while its session records"), ClosedFiles.Num(), 0);
	Sink->EndSession();

	if (TestEqual(TEXT("EndSession reports the session's file"), ClosedFiles.Num(), 1))
	{
		TestEqual(TEXT("Reported session ID"), ClosedFiles[0].SessionId, FString(TEXT("session-a")));
		TestTrue(TEXT("File is named after the session"), ClosedFiles[0].Filename.EndsWith(TEXT("-session-a.jsonl")));
		TestEqual(TEXT("File holds the session's records"), LoadLines(ClosedFiles[0].Filename).Num(), 2);
	}

	// Warned once per ended session, so a script that keeps recording after its session ends doesn't flood the log
	AddExpectedMessage(TEXT("after its telemetry session ended"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	Sink->RecordTelemetry(MakeCounterRecord(3));
	Sink->RecordTelemetry(MakeCounterRecord(3));
	Sink->BeginSession(TEXT("session-b"));
	Sink->BeginSession(TEXT("session-c"));
	TestEqual(TEXT("Records between sessions and empty sessions produce no file"), ClosedFiles.Num(), 1);

	Sink->RecordTelemetry(MakeCounterRecord(4));
	Sink->Deinitialize();

	if (TestEqual(TEXT("Deinitialize reports the open file"), ClosedFiles.Num(), 2))
	{
		TestEqual(TEXT("Reported session ID after BeginSession without EndSession"), ClosedFiles[1].SessionId, FString(TEXT("session-c")));
		TestEqual(TEXT("File holds only its own session's records"), LoadLines(ClosedFiles[1].Filename).Num(), 1);
	}

	// As the subsystem does when the sink is removed and added again
	Sink->Initialize();
	Sink->RecordTelemetry(MakeCounterRecord(5));
	Sink->RecordTelemetry(MakeCounterRecord(6));
	Sink->Deinitialize();

	if (TestEqual(TEXT("A sink initialized again records"), ClosedFiles.Num(), 3))
	{
		TestEqual(TEXT("Initializing again forgets the session ID"), ClosedFiles[2].SessionId, FString());
		TestEqual(TEXT("Initializing again uses the requested file, which nothing has written yet"), ClosedFiles[2].Filename, Sink->Filename);
		TestEqual(TEXT("File holds the records since initializing again"), LoadLines(ClosedFiles[2].Filename).Num(), 2);
	}

	Sink->Initialize();
	Sink->RecordTelemetry(MakeCounterRecord(7));
	Sink->Deinitialize();

	if (TestEqual(TEXT("A sink initialized a third time records"), ClosedFiles.Num(), 4))
	{
		TestTrue(TEXT("Initializing again doesn't reuse a file the sink wrote"), ClosedFiles[3].Filename.EndsWith(TEXT("_2.jsonl")));
		TestEqual(TEXT("File holds only the records since initializing again"), LoadLines(ClosedFiles[3].Filename).Num(), 1);
	}

	// '@' isn't valid in a filename, so both IDs are named "a_b"
	Sink->Initialize();
	Sink->BeginSession(TEXT("a@b"));
	Sink->RecordTelemetry(MakeCounterRecord(7));
	Sink->BeginSession(TEXT("a_b"));
	Sink->RecordTelemetry(MakeCounterRecord(8));
	Sink->RecordTelemetry(MakeCounterRecord(9));
	Sink->BeginSession(TEXT("a_b"));
	Sink->RecordTelemetry(MakeCounterRecord(10));
	Sink->RecordTelemetry(MakeCounterRecord(11));
	Sink->RecordTelemetry(MakeCounterRecord(12));
	Sink->Deinitialize();

	if (TestEqual(TEXT("Sessions with matching names each report a file"), ClosedFiles.Num(), 7))
	{
		TestTrue(TEXT("Session IDs that only differ in invalid characters get distinct files"),
			ClosedFiles[4].Filename.EndsWith(TEXT("-a_b.jsonl")) && ClosedFiles[5].Filename.EndsWith(TEXT("-a_b_2.jsonl")));
		TestTrue(TEXT("A repeated session ID gets a distinct file"), ClosedFiles[6].Filename.EndsWith(TEXT("-a_b_3.jsonl")));
		TestEqual(TEXT("First file keeps its session's records"), LoadLines(ClosedFiles[4].Filename).Num(), 1);
		TestEqual(TEXT("Second file keeps its session's records"), LoadLines(ClosedFiles[5].Filename).Num(), 2);
		TestEqual(TEXT("Third file keeps its session's records"), LoadLines(ClosedFiles[6].Filename).Num(), 3);
	}

	DeleteClosedFiles(ClosedFiles);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTelemetryFileSinkSizeLimitTest,
	"System.Verse.Telemetry.FileSink.SizeLimit",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVerseTelemetryFileSinkSizeLimitTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseTelemetry::Tests;

	// Each record serializes to a line of the same length, so the limit is set to fit one and a half of them
	TArray<FClosedFileEvent> MeasureFiles;
	TStrongObjectPtr<UVerseTelemetryFileSink> MeasureSink = MakeTestFileSink(MeasureFiles);
	MeasureSink->Initialize();
	MeasureSink->RecordTelemetry(MakeCounterRecord(1));
	MeasureSink->Deinitialize();
	if (!TestEqual(TEXT("Measuring sink wrote one file"), MeasureFiles.Num(), 1))
	{
		return false;
	}
	const int64 LineBytes = IFileManager::Get().FileSize(*MeasureFiles[0].Filename);
	DeleteClosedFiles(MeasureFiles);

	TArray<FClosedFileEvent> ClosedFiles;
	TStrongObjectPtr<UVerseTelemetryFileSink> Sink = MakeTestFileSink(ClosedFiles, LineBytes + LineBytes / 2);
	Sink->Initialize();

	AddExpectedMessage(TEXT("reached the limit"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	Sink->BeginSession(TEXT("limited"));
	Sink->RecordTelemetry(MakeCounterRecord(1));
	Sink->RecordTelemetry(MakeCounterRecord(2));
	Sink->RecordTelemetry(MakeCounterRecord(3));
	Sink->EndSession();

	if (TestEqual(TEXT("Limited session reports its file"), ClosedFiles.Num(), 1))
	{
		TestEqual(TEXT("Records past the limit are discarded"), LoadLines(ClosedFiles[0].Filename).Num(), 1);
	}

	Sink->BeginSession(TEXT("next"));
	Sink->RecordTelemetry(MakeCounterRecord(4));
	Sink->Deinitialize();

	if (TestEqual(TEXT("Next session reports its file"), ClosedFiles.Num(), 2))
	{
		TestEqual(TEXT("The limit is per session"), LoadLines(ClosedFiles[1].Filename).Num(), 1);
	}

	// As the subsystem does when the sink is removed and added again
	Sink->Initialize();
	Sink->RecordTelemetry(MakeCounterRecord(5));
	Sink->Deinitialize();

	if (TestEqual(TEXT("A sink initialized again reports its file"), ClosedFiles.Num(), 3))
	{
		TestEqual(TEXT("Initializing again resets the limit"), LoadLines(ClosedFiles[2].Filename).Num(), 1);
	}

	DeleteClosedFiles(ClosedFiles);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTelemetrySubsystemTest,
	"System.Verse.Telemetry.Subsystem",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVerseTelemetrySubsystemTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseTelemetry::Tests;
	
	if (!TestNotNull(TEXT("GEngine"), GEngine))
	{
		return false;
	}
	
	CA_ASSUME(GEngine);

	UVerseTelemetrySubsystem* Subsystem = GEngine->GetEngineSubsystem<UVerseTelemetrySubsystem>();
	if (!TestNotNull(TEXT("Verse telemetry subsystem"), Subsystem))
	{
		return false;
	}
	
	CA_ASSUME(Subsystem);

	// The subsystem is shared with the rest of the process, so its resource attributes are put back afterwards
	const TSharedRef<const TArray<FVerseTelemetryAttribute>> OriginalAttributes = Subsystem->GetResourceAttributes();
	Subsystem->ClearResourceAttributes();

	Subsystem->SetResourceAttribute(TEXT("test.attribute"), FVerseTelemetryAttributeValue(TInPlaceType<int64>(), 1));
	const TSharedRef<const TArray<FVerseTelemetryAttribute>> FirstAttributes = Subsystem->GetResourceAttributes();
	Subsystem->SetResourceAttribute(TEXT("test.attribute"), FVerseTelemetryAttributeValue(TInPlaceType<int64>(), 2));
	const TSharedRef<const TArray<FVerseTelemetryAttribute>> SecondAttributes = Subsystem->GetResourceAttributes();

	if (TestEqual(TEXT("Set adds an attribute"), FirstAttributes->Num(), 1))
	{
		TestEqual(TEXT("Earlier snapshot is unchanged"), (*FirstAttributes)[0].Value.Get<int64>(), int64(1));
	}
	if (TestEqual(TEXT("Setting a key again replaces it"), SecondAttributes->Num(), 1))
	{
		TestEqual(TEXT("Replaced value"), (*SecondAttributes)[0].Value.Get<int64>(), int64(2));
	}

	AddExpectedMessage(TEXT("can't be set directly"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	Subsystem->SetResourceAttribute(TEXT("service.name"), FVerseTelemetryAttributeValue(TInPlaceType<FString>(), TEXT("other")));
	TestEqual(TEXT("service.name is rejected"), Subsystem->GetResourceAttributes()->Num(), 1);

	Subsystem->ClearResourceAttributes();
	TestEqual(TEXT("Clear removes every attribute"), Subsystem->GetResourceAttributes()->Num(), 0);

	Subsystem->ClearResourceAttributes();
	for (const FVerseTelemetryAttribute& Attribute : *OriginalAttributes)
	{
		Subsystem->SetResourceAttribute(Attribute.Key, Attribute.Value);
	}

	TArray<FClosedFileEvent> ClosedFiles;
	TStrongObjectPtr<UVerseTelemetryFileSink> Sink = MakeTestFileSink(ClosedFiles);
	Subsystem->AddSink(Sink.Get());
	Subsystem->AddSink(Sink.Get());

	Subsystem->RecordTelemetry(MakeCounterRecord(1));
	Subsystem->RemoveSink(Sink.Get());

	// If no other sinks are configured, this is the process's first record with no sinks
	AddExpectedMessage(TEXT("No Verse telemetry sinks"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, false);
	Subsystem->RecordTelemetry(MakeCounterRecord(2));

	if (TestEqual(TEXT("RemoveSink deinitializes the sink, closing its file"), ClosedFiles.Num(), 1))
	{
		TestEqual(TEXT("Sink added twice records once, and nothing after removal"), LoadLines(ClosedFiles[0].Filename).Num(), 1);
	}

	DeleteClosedFiles(ClosedFiles);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
