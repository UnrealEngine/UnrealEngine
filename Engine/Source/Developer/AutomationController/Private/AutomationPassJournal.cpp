// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutomationPassJournal.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Containers/StringConv.h"
#include "Serialization/Archive.h"
#include "Templates/UniquePtr.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogAutomationPassJournal, Log, All);

namespace UE::AutomationPassJournal::Private
{
	static const TCHAR* TypeHeader = TEXT("header");
	static const TCHAR* TypeDevice = TEXT("device");
	static const TCHAR* TypeTestStarted = TEXT("testStarted");
	static const TCHAR* TypeTestResult = TEXT("testResult");
	static const TCHAR* TypeComparisonExport = TEXT("comparisonExport");
	static const TCHAR* TypeSnapshot = TEXT("snapshot");
	static const TCHAR* KeyType = TEXT("type");
	static const TCHAR* KeySeq = TEXT("seq");
	static const TCHAR* KeyPassDuration = TEXT("passDuration");
	static const TCHAR* KeyComparisonExportDirectory = TEXT("comparisonExportDirectory");

	// Visits each line of a UTF-8 text file as it is read, so the file is never held whole; a last line without a newline is visited too.
	// Visit returns false to stop. False when the file cannot be opened or read.
	static bool ForEachLine(const FString& Path, TFunctionRef<bool(FString&)> Visit)
	{
		// FILEREAD_AllowWrite opens with write sharing, so the read succeeds while the writer holds the file (Windows share modes).
		TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_AllowWrite));
		if (!Reader)
		{
			return false;
		}
		TArray<uint8> Chunk;
		Chunk.SetNumUninitialized(1024 * 1024);
		TArray<uint8> Pending;
		bool bFirstLine = true;
		auto Emit = [&Pending, &bFirstLine, &Visit]() -> bool
		{
			int32 Offset = 0;
			if (bFirstLine && Pending.Num() >= 3 && Pending[0] == 0xEF && Pending[1] == 0xBB && Pending[2] == 0xBF)
			{
				Offset = 3;
			}
			bFirstLine = false;
			auto Converted = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(Pending.GetData() + Offset), Pending.Num() - Offset);
			FString Line = FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
			Pending.Reset();
			return Visit(Line);
		};
		int64 Remaining = Reader->TotalSize();
		while (Remaining > 0)
		{
			const int64 Count = FMath::Min<int64>(Remaining, Chunk.Num());
			Reader->Serialize(Chunk.GetData(), Count);
			if (Reader->IsError())
			{
				return false;
			}
			Remaining -= Count;
			int64 LineStart = 0;
			for (int64 Index = 0; Index < Count; ++Index)
			{
				if (Chunk[Index] == '\n')
				{
					Pending.Append(Chunk.GetData() + LineStart, static_cast<int32>(Index - LineStart));
					LineStart = Index + 1;
					if (!Emit())
					{
						return true;
					}
				}
			}
			Pending.Append(Chunk.GetData() + LineStart, static_cast<int32>(Count - LineStart));
		}
		if (Pending.Num() > 0)
		{
			Emit();
		}
		return true;
	}

	/** Adds the device, or replaces the record of the same instance so a later update (the device log path) wins. */
	static void MergeDevice(TArray<FAutomationDeviceInfo>& Devices, const FAutomationDeviceInfo& Device)
	{
		FAutomationDeviceInfo* Existing = Devices.FindByPredicate([&Device](const FAutomationDeviceInfo& Known) { return Known.Instance == Device.Instance; });
		if (Existing)
		{
			*Existing = Device;
		}
		else
		{
			Devices.Add(Device);
		}
	}
}

const TCHAR* FAutomationPassJournal::FileName = TEXT("report.events.jsonl");

FString FAutomationPassJournal::GetPath(const FString& ReportExportPath)
{
	return ReportExportPath / FileName;
}

FAutomationPassJournal::FAutomationPassJournal() = default;

FAutomationPassJournal::~FAutomationPassJournal()
{
	Close();
}

bool FAutomationPassJournal::Open(const FString& ReportExportPath, bool bAppend, int32 FirstSeq)
{
	Close();
	// Set before the open, so a pass whose journal cannot open still numbers its records from FirstSeq (rule 7 in AutomationPassJournal.h).
	Seq = FirstSeq;
	Path = GetPath(ReportExportPath);
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	PlatformFile.CreateDirectoryTree(*ReportExportPath);

	// A crash can leave a torn last line. The next record must start a line of its own, or a reader drops both.
	bNeedsNewline = false;
	bWriteFailureLogged = false;
	bSetAsideFailureLogged = false;
	if (bAppend)
	{
		TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path));
		if (Reader.IsValid() && Reader->TotalSize() > 0)
		{
			uint8 Last = 0;
			Reader->Seek(Reader->TotalSize() - 1);
			Reader->Serialize(&Last, 1);
			bNeedsNewline = Last != '\n';
		}
	}

	for (int32 Attempt = 1; Attempt <= 3 && !File.IsValid(); ++Attempt)
	{
		File.Reset(PlatformFile.OpenWrite(*Path, bAppend, /*bAllowRead*/ true));
		if (!File.IsValid() && Attempt < 3)
		{
			FPlatformProcess::Sleep(0.05f);
		}
	}
	if (!File.IsValid())
	{
		// The file stays until a render of this pass sets it aside (Abandon). The sequence moves past its last record when it can be read,
		// so a reader prefers the renders (rule 7 in AutomationPassJournal.h).
		if (FPaths::FileExists(Path))
		{
			FAutomatedTestPassResults Unused;
			int32 StaleLastSeq = 0;
			FAutomationPassJournal::Load(ReportExportPath, Unused, StaleLastSeq);
			Seq = FMath::Max(Seq, StaleLastSeq);
		}
		UE_LOGF(LogAutomationPassJournal, Error, "Could not open the pass journal '%ls' for writing; the pass runs without a crash-time record.", *Path);
		return false;
	}
	return true;
}

void FAutomationPassJournal::Abandon()
{
	Close();
	if (Path.IsEmpty() || !FPaths::FileExists(Path))
	{
		return;
	}
	if (SetAsideFile())
	{
		UE_LOGF(LogAutomationPassJournal, Error, "The pass journal '%ls' was set aside; index.json carries the pass from here.", *Path);
	}
	else if (!bSetAsideFailureLogged)
	{
		// Retried at each later render of the faulted pass and logged once.
		bSetAsideFailureLogged = true;
		UE_LOGF(LogAutomationPassJournal, Error, "The pass journal '%ls' could not be moved or deleted; index.json carries the pass from here, numbered past that journal's last record.", *Path);
	}
}

bool FAutomationPassJournal::SetAsideFile()
{
	// Moved to .stale for forensics, or deleted when the move fails. A file another process holds may allow neither.
	const FString StalePath = Path + TEXT(".stale");
	if (IFileManager::Get().Move(*StalePath, *Path, /*Replace*/ true, /*EvenIfReadOnly*/ true, /*Attributes*/ false, /*bDoNotRetryOrError*/ true))
	{
		return true;
	}
	return IFileManager::Get().Delete(*Path, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true) && !FPaths::FileExists(Path);
}

void FAutomationPassJournal::Close()
{
	if (File.IsValid())
	{
		File->Flush(/*bFullFlush*/ true);
	}
	File.Reset();
}

bool FAutomationPassJournal::WriteRecord(const TCHAR* Type, const TSharedRef<FJsonObject>& Payload, const double* PassDuration, const FString* ComparisonExportDirectory)
{
	using namespace UE::AutomationPassJournal::Private;
	// The number is taken whether or not the record reaches the file, so a lost record leaves a gap (rule 4 in AutomationPassJournal.h).
	const int32 RecordSeq = ++Seq;
	if (!File.IsValid())
	{
		return false;
	}
	TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetStringField(KeyType, Type);
	Record->SetNumberField(KeySeq, RecordSeq);
	Record->SetObjectField(Type, Payload);
	if (PassDuration)
	{
		Record->SetNumberField(KeyPassDuration, *PassDuration);
	}
	if (ComparisonExportDirectory && !ComparisonExportDirectory->IsEmpty())
	{
		Record->SetStringField(KeyComparisonExportDirectory, *ComparisonExportDirectory);
	}

	FString Line;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
	if (!FJsonSerializer::Serialize(Record, Writer))
	{
		UE_LOGF(LogAutomationPassJournal, Error, "Could not serialize a '%ls' record for the pass journal.", Type);
		return false;
	}
	Line += TEXT("\n");

	if (bNeedsNewline)
	{
		const uint8 Newline = '\n';
		if (!File->Write(&Newline, 1))
		{
			return false;
		}
		bNeedsNewline = false;
	}

	// Unbuffered in this process, so another process reads the record as soon as the call returns. The disk sync is left to Close:
	// only a power loss takes the page cache with it, and a sync per record would cost the game thread two disk waits per test.
	FTCHARToUTF8 Utf8(*Line);
	if (!File->Write(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()))
	{
		// Part of the line may be in the file. The next record starts a new line, so that fragment is dropped alone.
		bNeedsNewline = true;
		if (!bWriteFailureLogged)
		{
			bWriteFailureLogged = true;
			UE_LOGF(LogAutomationPassJournal, Error, "Could not append a '%ls' record to the pass journal '%ls'.", Type, *Path);
		}
		return false;
	}
	return true;
}

template<typename StructType>
bool FAutomationPassJournal::WriteStructRecord(const TCHAR* Type, const StructType& Payload, const double* PassDuration, const FString* ComparisonExportDirectory)
{
	if (!File.IsValid())
	{
		++Seq;
		return false;
	}
	TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
	if (!FJsonObjectConverter::UStructToJsonObject(StructType::StaticStruct(), &Payload, Object))
	{
		// The number is taken for the lost record (rule 4 in AutomationPassJournal.h).
		++Seq;
		UE_LOGF(LogAutomationPassJournal, Error, "Could not convert a '%ls' record to JSON for the pass journal.", Type);
		return false;
	}
	return WriteRecord(Type, Object, PassDuration, ComparisonExportDirectory);
}

bool FAutomationPassJournal::WriteHeader(const FAutomationPassJournalHeader& Header)
{
	return WriteStructRecord(UE::AutomationPassJournal::Private::TypeHeader, Header);
}

bool FAutomationPassJournal::WriteDevice(const FAutomationDeviceInfo& Device)
{
	return WriteStructRecord(UE::AutomationPassJournal::Private::TypeDevice, Device);
}

bool FAutomationPassJournal::WriteTestStarted(const FAutomationPassJournalTestStarted& Started)
{
	return WriteStructRecord(UE::AutomationPassJournal::Private::TypeTestStarted, Started);
}

bool FAutomationPassJournal::WriteTestResult(const FAutomatedTestResult& Result, float PassDuration, const FString* ComparisonExportDirectory)
{
	const double PassDurationValue = PassDuration;
	return WriteStructRecord(UE::AutomationPassJournal::Private::TypeTestResult, Result, &PassDurationValue, ComparisonExportDirectory);
}

bool FAutomationPassJournal::WriteComparisonExport(const FString& Directory)
{
	FAutomationPassJournalComparisonExport Export;
	Export.Directory = Directory;
	return WriteStructRecord(UE::AutomationPassJournal::Private::TypeComparisonExport, Export);
}

bool FAutomationPassJournal::WriteSnapshot(const FString& SnapshotFile)
{
	FAutomationPassJournalSnapshot Snapshot;
	Snapshot.Seq = Seq;
	Snapshot.File = SnapshotFile;
	return WriteStructRecord(UE::AutomationPassJournal::Private::TypeSnapshot, Snapshot);
}

FAutomationPassJournalHeader FAutomationPassJournal::MakeHeader(const FAutomatedTestPassResults& Results, const FString& ReportExportPath)
{
	FAutomationPassJournalHeader Header;
	Header.StartedOn = FDateTime::UtcNow();
	Header.ReportExportPath = ReportExportPath;
	Header.PassId = Results.JournalPassId;
	Header.Devices = Results.Devices;
	Header.PlannedTests.Reserve(Results.Tests.Num());
	for (const FAutomatedTestResult& Test : Results.Tests)
	{
		FAutomationPassJournalPlannedTest& Planned = Header.PlannedTests.AddDefaulted_GetRef();
		Planned.TestDisplayName = Test.TestDisplayName;
		Planned.FullTestPath = Test.FullTestPath;
		Planned.Tags = Test.Tags;
	}
	return Header;
}

bool FAutomationPassJournal::ReadPassId(const FString& ReportExportPath, FString& OutPassId)
{
	using namespace UE::AutomationPassJournal::Private;
	OutPassId.Reset();
	// The first record that parses must be the header, or the journal cannot be placed.
	bool bIsHeader = false;
	bool bDecided = false;
	const bool bRead = ForEachLine(GetPath(ReportExportPath), [&](FString& Line) -> bool
	{
		Line.TrimEndInline();
		if (Line.IsEmpty())
		{
			return true;
		}
		TSharedPtr<FJsonObject> Record;
		FString Type;
		const TSharedPtr<FJsonObject>* Payload = nullptr;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Line), Record) || !Record.IsValid())
		{
			// A torn line before the first header, left by a crash during the first write. The header a relaunch wrote follows.
			return true;
		}
		bDecided = true;
		if (Record->TryGetStringField(KeyType, Type) && Type == TypeHeader && Record->TryGetObjectField(Type, Payload) && Payload->IsValid())
		{
			(*Payload)->TryGetStringField(TEXT("passId"), OutPassId);
			bIsHeader = true;
		}
		return false;
	});
	return bRead && bDecided && bIsHeader;
}

int32 FAutomationPassJournal::ReadSnapshotSeq(const FString& ReportExportPath)
{
	FString Json;
	FAutomatedTestPassResults Snapshot;
	if (!FFileHelper::LoadFileToString(Json, *(ReportExportPath / TEXT("index.json")), FFileHelper::EHashOptions::None, FILEREAD_AllowWrite)
		|| !FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Snapshot))
	{
		return 0;
	}
	return FMath::Max(0, Snapshot.JournalSeq);
}

bool FAutomationPassJournal::ClearPassState(const FString& ReportExportPath, bool bKeepSnapshot)
{
	bool bCleared = true;
	auto Remove = [&bCleared](const FString& FilePath)
	{
		IFileManager::Get().Delete(*FilePath, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
		if (FPaths::FileExists(FilePath))
		{
			UE_LOGF(LogAutomationPassJournal, Warning, "Could not remove '%ls' at the start of a pass; a later reader may take it for this pass's.", *FilePath);
			bCleared = false;
		}
	};
	const FString JournalPath = GetPath(ReportExportPath);
	if (FPaths::FileExists(JournalPath))
	{
		// Set aside, not deleted, since it may hold records no snapshot has (rule 1 in AutomationPassJournal.h). The retries cover a hold
		// that is about to end. A file that cannot be moved stays, and the caller runs the pass without a journal.
		const FString StalePath = JournalPath + TEXT(".stale");
		bool bSetAside = false;
		for (int32 Attempt = 1; Attempt <= 5 && !bSetAside; ++Attempt)
		{
			bSetAside = IFileManager::Get().Move(*StalePath, *JournalPath, /*Replace*/ true, /*EvenIfReadOnly*/ true, /*Attributes*/ false, /*bDoNotRetryOrError*/ true);
			if (!bSetAside && Attempt < 5)
			{
				FPlatformProcess::Sleep(0.2f);
			}
		}
		if (bSetAside)
		{
			UE_LOGF(LogAutomationPassJournal, Display, "The pass journal '%ls' was set aside as '%ls' at the start of a pass.", *JournalPath, *StalePath);
		}
		else
		{
			UE_LOGF(LogAutomationPassJournal, Warning, "The pass journal '%ls' could not be set aside at the start of a pass; it stays, and the pass runs without a journal.", *JournalPath);
			bCleared = false;
		}
	}
	// A leftover temp file must not be finished into a later pass.
	Remove(ReportExportPath / TEXT("index.json.tmp"));
	if (!bKeepSnapshot)
	{
		Remove(ReportExportPath / TEXT("index.json"));
	}
	return bCleared;
}

void FAutomationPassJournal::NoteUnopenable(const FString& ReportExportPath, int32 FirstSeq)
{
	// The path lets Abandon retry the set-aside at each render. The sequence moves past the file's last record when it can be read
	// (rule 7 in AutomationPassJournal.h) and stays at FirstSeq otherwise.
	Close();
	Seq = FirstSeq;
	Path = GetPath(ReportExportPath);
	if (FPaths::FileExists(Path))
	{
		FAutomatedTestPassResults Unused;
		int32 StaleLastSeq = 0;
		FAutomationPassJournal::Load(ReportExportPath, Unused, StaleLastSeq);
		Seq = FMath::Max(Seq, StaleLastSeq);
	}
}

bool FAutomationPassJournal::FinishInterruptedSnapshot(const FString& ReportExportPath)
{
	const FString SnapshotPath = ReportExportPath / TEXT("index.json");
	const FString TempPath = SnapshotPath + TEXT(".tmp");
	if (!FPaths::FileExists(SnapshotPath) && FPaths::FileExists(TempPath))
	{
		if (IFileManager::Get().Move(*SnapshotPath, *TempPath, /*Replace*/ false, /*EvenIfReadOnly*/ true, /*Attributes*/ false, /*bDoNotRetryOrError*/ true))
		{
			UE_LOGF(LogAutomationPassJournal, Warning, "index.json under '%ls' was absent beside a replacement (complete, or torn if the crash cut the temp write itself); the replacement was moved into place.", *ReportExportPath);
		}
	}
	return FPaths::FileExists(SnapshotPath);
}

bool FAutomationPassJournal::Load(const FString& ReportExportPath, FAutomatedTestPassResults& OutResults, int32& OutLastSeq, int32* OutDroppedLines, int32* OutMissingRecords)
{
	return Fold(ReportExportPath, OutResults, 0, /*bRequireHeader*/ true, OutLastSeq, OutDroppedLines, OutMissingRecords);
}

bool FAutomationPassJournal::Replay(const FString& ReportExportPath, FAutomatedTestPassResults& InOutResults, int32 AfterSeq, int32& OutLastSeq, int32* OutDroppedLines, int32* OutMissingRecords)
{
	return Fold(ReportExportPath, InOutResults, AfterSeq, /*bRequireHeader*/ false, OutLastSeq, OutDroppedLines, OutMissingRecords);
}

bool FAutomationPassJournal::Fold(const FString& ReportExportPath, FAutomatedTestPassResults& InOutResults, int32 AfterSeq, bool bRequireHeader, int32& OutLastSeq, int32* OutDroppedLines, int32* OutMissingRecords)
{
	using namespace UE::AutomationPassJournal::Private;

	OutLastSeq = 0;
	int32 Dropped = 0;
	if (OutDroppedLines)
	{
		*OutDroppedLines = 0;
	}
	if (OutMissingRecords)
	{
		*OutMissingRecords = 0;
	}

	// Folded into a copy and adopted only on success, so a damaged journal never half-fills the caller's state. A replay starts from the
	// snapshot passed in and applies the records above its number (rule 3 in AutomationPassJournal.h). A load starts from nothing.
	FAutomatedTestPassResults Folded = bRequireHeader ? FAutomatedTestPassResults() : InOutResults;
	TMap<FString, int32> IndexByPath;
	for (int32 Index = 0; Index < Folded.Tests.Num(); ++Index)
	{
		IndexByPath.Add(Folded.Tests[Index].FullTestPath, Index);
	}
	TSet<int32> SeenSeqs;
	double LastPassDuration = -1.0;
	bool bHaveHeader = false;
	// Numbers below the first header never existed (rule 1 in AutomationPassJournal.h).
	int32 FirstHeaderSeq = 0;

	auto FindOrAddTest = [&Folded, &IndexByPath](const FString& FullTestPath) -> FAutomatedTestResult&
	{
		if (const int32* Index = IndexByPath.Find(FullTestPath))
		{
			return Folded.Tests[*Index];
		}
		IndexByPath.Add(FullTestPath, Folded.Tests.Num());
		FAutomatedTestResult& Test = Folded.Tests.AddDefaulted_GetRef();
		Test.FullTestPath = FullTestPath;
		return Test;
	};

	// One record per line, read as the file is streamed.
	auto VisitLine = [&](FString& Line) -> bool
	{
		Line.TrimEndInline();
		if (Line.IsEmpty())
		{
			return true;
		}

		TSharedPtr<FJsonObject> Record;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Line);
		FString Type;
		const TSharedPtr<FJsonObject>* Payload = nullptr;
		if (!FJsonSerializer::Deserialize(Reader, Record) || !Record.IsValid()
			|| !Record->TryGetStringField(KeyType, Type) || !Record->TryGetObjectField(Type, Payload) || !Payload->IsValid())
		{
			// A torn last line after a crash, or a damaged line. The records around it still stand.
			++Dropped;
			return true;
		}
		double SeqValue = 0;
		Record->TryGetNumberField(KeySeq, SeqValue);
		// A sequence outside int32 comes from a damaged or edited journal and must not steer the next writer.
		int32 RecordSeq = 0;
		if (FMath::IsFinite(SeqValue) && SeqValue >= 1.0 && SeqValue < static_cast<double>(MAX_int32))
		{
			RecordSeq = static_cast<int32>(SeqValue);
		}
		if (FirstHeaderSeq == 0 && Type == TypeHeader && RecordSeq > 0)
		{
			// Where the journal began: a fold counts missing numbers from here (rule 1 in AutomationPassJournal.h).
			FirstHeaderSeq = RecordSeq;
		}
		if (AfterSeq > 0 && RecordSeq <= AfterSeq)
		{
			// Covered by the snapshot the fold starts from (rule 3 in AutomationPassJournal.h).
			OutLastSeq = FMath::Max(OutLastSeq, RecordSeq);
			return true;
		}
		double PassDuration = 0.0;
		const bool bHasPassDuration = Record->TryGetNumberField(KeyPassDuration, PassDuration);
		const TSharedRef<FJsonObject> PayloadRef = Payload->ToSharedRef();

		if (Type == TypeHeader)
		{
			FAutomationPassJournalHeader Header;
			if (!FJsonObjectConverter::JsonObjectToUStruct(PayloadRef, &Header))
			{
				++Dropped;
				return true;
			}
			for (const FAutomationDeviceInfo& Device : Header.Devices)
			{
				MergeDevice(Folded.Devices, Device);
			}
			for (const FAutomationPassJournalPlannedTest& Planned : Header.PlannedTests)
			{
				if (Planned.FullTestPath.IsEmpty())
				{
					continue;
				}
				FAutomatedTestResult& Test = FindOrAddTest(Planned.FullTestPath);
				if (Test.TestDisplayName.IsEmpty())
				{
					Test.TestDisplayName = Planned.TestDisplayName;
				}
				if (Test.Tags.IsEmpty())
				{
					Test.Tags = Planned.Tags;
				}
			}
			if (Folded.JournalPassId.IsEmpty())
			{
				Folded.JournalPassId = Header.PassId;
			}
			bHaveHeader = true;
		}
		else if (Type == TypeDevice)
		{
			FAutomationDeviceInfo Device;
			if (!FJsonObjectConverter::JsonObjectToUStruct(PayloadRef, &Device))
			{
				++Dropped;
				return true;
			}
			MergeDevice(Folded.Devices, Device);
		}
		else if (Type == TypeTestStarted)
		{
			FAutomationPassJournalTestStarted Started;
			if (!FJsonObjectConverter::JsonObjectToUStruct(PayloadRef, &Started) || Started.FullTestPath.IsEmpty())
			{
				++Dropped;
				return true;
			}
			FAutomatedTestResult& Test = FindOrAddTest(Started.FullTestPath);
			Test.State = EAutomationState::InProcess;
			Test.DeviceInstance = Started.DeviceInstance;
			Test.DateTime = Started.DateTime;
		}
		else if (Type == TypeTestResult)
		{
			FAutomatedTestResult Result;
			// A result without a state is no result: the default state would read as not run and undo what the test did.
			if (!PayloadRef->HasField(TEXT("state")) || !FJsonObjectConverter::JsonObjectToUStruct(PayloadRef, &Result) || Result.FullTestPath.IsEmpty())
			{
				++Dropped;
				return true;
			}
			FindOrAddTest(Result.FullTestPath) = Result;
			// The export this result completed travels on its record.
			FString ExportDirectory;
			if (Record->TryGetStringField(KeyComparisonExportDirectory, ExportDirectory) && !ExportDirectory.IsEmpty())
			{
				Folded.ComparisonExported = true;
				Folded.ComparisonExportDirectory = ExportDirectory;
			}
		}
		else if (Type == TypeComparisonExport)
		{
			FAutomationPassJournalComparisonExport Export;
			if (!FJsonObjectConverter::JsonObjectToUStruct(PayloadRef, &Export))
			{
				++Dropped;
				return true;
			}
			Folded.ComparisonExported = true;
			Folded.ComparisonExportDirectory = Export.Directory;
		}
		// A snapshot marker changes nothing. An unknown type comes from a newer writer and contributes only its number and the pass total
		// it may carry. A payload that did not import left above and counts as lost (rule 6 in AutomationPassJournal.h).
		if (RecordSeq > 0)
		{
			SeenSeqs.Add(RecordSeq);
			OutLastSeq = FMath::Max(OutLastSeq, RecordSeq);
		}
		if (bHasPassDuration)
		{
			LastPassDuration = PassDuration;
		}
		return true;
	};
	if (!ForEachLine(GetPath(ReportExportPath), VisitLine))
	{
		return false;
	}

	if (OutDroppedLines)
	{
		*OutDroppedLines = Dropped;
	}
	if (OutMissingRecords)
	{
		const int32 CountedFrom = AfterSeq > 0 ? AfterSeq : FMath::Max(0, FirstHeaderSeq - 1);
		*OutMissingRecords = FMath::Max(0, OutLastSeq - CountedFrom - SeenSeqs.Num());
	}
	if (bRequireHeader && !bHaveHeader)
	{
		return false;
	}

	const float BaseTotalDuration = Folded.TotalDuration;
	Folded.ReBuildTestsMapIndex();
	Folded.RecomputeSummary();
	if (LastPassDuration >= 0.0)
	{
		// The last pass total recorded stands: a sum of retained durations cannot reproduce a total accumulated per execution.
		Folded.TotalDuration = static_cast<float>(LastPassDuration);
	}
	else if (!bRequireHeader)
	{
		Folded.TotalDuration = BaseTotalDuration;
	}
	Folded.JournalSeq = FMath::Max(Folded.JournalSeq, OutLastSeq);
	Folded.IsRequired = InOutResults.IsRequired;
	InOutResults = MoveTemp(Folded);
	return true;
}
