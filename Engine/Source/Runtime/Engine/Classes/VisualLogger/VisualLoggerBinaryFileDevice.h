// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8
#include "CoreMinimal.h"
#include "EngineDefines.h"
#endif // UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8

#include "VisualLogger/VisualLoggerDefines.h"

#define VISLOG_FILENAME_EXT TEXT("bvlog")

#if UE_DEBUG_RECORDING_USING_VLOG

#include "VisualLogger/VisualLoggerTypes.h"

class FVisualLoggerBinaryFileDevice : public FVisualLogDevice
{
public:
	static FVisualLoggerBinaryFileDevice& Get()
	{
		static FVisualLoggerBinaryFileDevice GDevice;
		return GDevice;
	}

	FVisualLoggerBinaryFileDevice();
	virtual void Cleanup(bool bReleaseMemory = false) override;
	virtual void StartRecordingToFile(double TimeStamp) override;
	virtual void StopRecordingToFile(double TimeStamp) override;
	virtual void DiscardRecordingToFile() override;
	virtual void SetFileName(const FString& InFileName) override;
	virtual void Serialize(const UObject* InLogOwner, const FName& InOwnerName, const FName& InOwnerDisplayName, const FName& InOwnerClassName, const FVisualLogEntry& InLogEntry) override;
	virtual void GetRecordedLogs(TArray<FVisualLogEntryItem>& RecordedLogs) const override { RecordedLogs = FrameCache; }
	virtual bool HasFlags(int32 InFlags) const override { return !!(InFlags & (EVisualLoggerDeviceFlags::CanSaveToFile | EVisualLoggerDeviceFlags::StoreLogsLocally)); }

	/**
	 * Path of the file the last StopRecordingToFile produced, as given to the file manager.
	 * That is the final name, or the temporary name when the rename failed.
	 * StartRecordingToFile clears it, whether or not it opens a file, so it is empty until the next stop.
	 * A stop that deleted the empty file or had no file to close leaves it empty.
	 */
	const FString& GetLastSavedFilePath() const { return LastSavedFilePath; }

	/** Whether a file is open for the recording in progress; false when StartRecordingToFile could not create it. */
	bool HasOpenFile() const { return FileArchive != nullptr; }

protected:
	int32 bUseCompression : 1;
	float FrameCacheLenght;
	double StartRecordingTime;
	double LastLogTimeStamp;
	FArchive* FileArchive;
	FString TempFileName;
	FString FileName;
	FString LastSavedFilePath;
	TArray<FVisualLogEntryItem> FrameCache;
};
#endif
