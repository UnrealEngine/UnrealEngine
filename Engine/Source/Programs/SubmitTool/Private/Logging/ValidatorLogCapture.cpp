// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Logging/ValidatorLogCapture.h"

#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "Logging/SubmitToolLog.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

FValidatorLogCapture::FValidatorLogCapture(const FString& InLogDirectory)
	: LogDirectory(InLogDirectory)
{
	GLog->AddOutputDevice(this);
	bRegistered = true;
}

FValidatorLogCapture::~FValidatorLogCapture()
{
	Close();
}

void FValidatorLogCapture::Close()
{
	if (bRegistered && GLog != nullptr)
	{
		GLog->RemoveOutputDevice(this);
	}
	bRegistered = false;
	FScopeLock Lock(&Mutex);
	for (TPair<FString, FValidatorLog>& Pair : Logs)
	{
		Pair.Value.File.Reset();
	}
}

void FValidatorLogCapture::Serialize(const TCHAR* InText, ELogVerbosity::Type InVerbosity, const FName& InCategory)
{
	const bool bResult = InCategory == LogValidatorsResult.GetCategoryName();
	if (InText == nullptr || (!bResult && InCategory != LogValidators.GetCategoryName()))
	{
		return;
	}
	const FString Text(InText);
	int32 CloseBracket = INDEX_NONE;
	if (!Text.StartsWith(TEXT("[")) || !Text.FindChar(TEXT(']'), CloseBracket) || CloseBracket < 2)
	{
		return;
	}
	const FString Name = Text.Mid(1, CloseBracket - 1);
	const ELogVerbosity::Type Verbosity = static_cast<ELogVerbosity::Type>(InVerbosity & ELogVerbosity::VerbosityMask);

	FScopeLock Lock(&Mutex);
	FValidatorLog& Entry = Logs.FindOrAdd(Name);
	if (bResult || Verbosity <= ELogVerbosity::Warning)
	{
		Entry.Lines.Add({ Verbosity, Text });
	}
	if (LogDirectory.IsEmpty())
	{
		return;
	}
	// A line logged to both categories in a row is written once.
	if (Text.Equals(Entry.LastWritten, ESearchCase::CaseSensitive) && InCategory != Entry.LastCategory)
	{
		Entry.LastWritten.Reset();
		return;
	}
	if (!Entry.File.IsValid() && Entry.FilePath.IsEmpty())
	{
		const FString BaseName = FPaths::MakeValidFileName(Name, TEXT('_'));
		FString FileName = BaseName;
		for (int32 Suffix = 2; FileNames.Contains(FileName); ++Suffix)
		{
			FileName = FString::Printf(TEXT("%s_%d"), *BaseName, Suffix);
		}
		FileNames.Add(FileName);
		Entry.FilePath = FPaths::Combine(LogDirectory, FileName + TEXT(".log"));
		Entry.File.Reset(IFileManager::Get().CreateFileWriter(*Entry.FilePath, FILEWRITE_AllowRead));
	}
	if (Entry.File.IsValid())
	{
		const FTCHARToUTF8 Utf8(*FString::Printf(TEXT("%s: %s\n"), ToString(Verbosity), *Text));
		Entry.File->Serialize(const_cast<ANSICHAR*>(Utf8.Get()), Utf8.Length());
		Entry.LastWritten = Text;
		Entry.LastCategory = InCategory;
	}
}

TArray<FValidatorLogCapture::FLine> FValidatorLogCapture::TakeLines(const FString& InValidatorName, const TSet<FString>& InReported)
{
	FScopeLock Lock(&Mutex);
	FValidatorLog* Entry = Logs.Find(InValidatorName);
	if (Entry == nullptr)
	{
		return {};
	}
	if (Entry->File.IsValid())
	{
		Entry->File->Flush();
	}
	TArray<FLine> Lines;
	TSet<FString> Seen;
	for (FLine& Line : Entry->Lines)
	{
		bool bAlreadySeen = false;
		Seen.Add(Line.Text, &bAlreadySeen);
		if (!bAlreadySeen && !InReported.Contains(Line.Text))
		{
			Lines.Add(MoveTemp(Line));
		}
	}
	Entry->Lines.Reset();
	return Lines;
}

FString FValidatorLogCapture::GetLogFile(const FString& InValidatorName) const
{
	FScopeLock Lock(&Mutex);
	const FValidatorLog* Entry = Logs.Find(InValidatorName);
	return Entry != nullptr && Entry->File.IsValid() ? Entry->FilePath : FString();
}
