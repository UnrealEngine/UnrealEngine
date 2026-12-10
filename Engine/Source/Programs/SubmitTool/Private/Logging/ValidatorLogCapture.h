// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Misc/OutputDevice.h"
#include "Serialization/Archive.h"

/// The LogValidators and LogValidatorsResult lines of a run, kept by the "[<validator name>]" tag that leads each line,
/// so every validator's own log reaches its headless validator_finished event, whether or not it went through LogFailure
/// or LogNote. Each validator's lines are also written in full to <InLogDirectory>/<validator name>.log, the name made a
/// valid file name and given a _<n> suffix when another validator's name already maps to it.
class FValidatorLogCapture : public FOutputDevice
{
public:
	struct FLine
	{
		ELogVerbosity::Type Verbosity;
		FString Text;
	};

	/// Adds itself to GLog; an empty InLogDirectory writes no files.
	explicit FValidatorLogCapture(const FString& InLogDirectory);
	virtual ~FValidatorLogCapture() override;
	FValidatorLogCapture(const FValidatorLogCapture&) = delete;
	FValidatorLogCapture& operator=(const FValidatorLogCapture&) = delete;

	/// Leaves GLog and closes the files.
	void Close();

	/// The validator's lines since the previous take, each once and none of InReported: every LogValidatorsResult line
	/// and every LogValidators warning or error. Flushes its file, so the file holds every line logged so far.
	TArray<FLine> TakeLines(const FString& InValidatorName, const TSet<FString>& InReported);

	/// The validator's full log file, empty when none was written.
	FString GetLogFile(const FString& InValidatorName) const;

	virtual void Serialize(const TCHAR* InText, ELogVerbosity::Type InVerbosity, const FName& InCategory) override;
	/// Unbuffered: GLog calls Serialize on the logging thread, so a validator's lines arrive before its finish event.
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
	virtual bool CanBeUsedOnAnyThread() const override { return true; }

private:
	struct FValidatorLog
	{
		TArray<FLine> Lines;
		TUniquePtr<FArchive> File;
		FString FilePath;
		FString LastWritten;
		FName LastCategory;
	};

	FString LogDirectory;
	mutable FCriticalSection Mutex;
	TMap<FString, FValidatorLog> Logs;
	/// Case-insensitive, as the file system may be.
	TSet<FString> FileNames;
	bool bRegistered = false;
};
