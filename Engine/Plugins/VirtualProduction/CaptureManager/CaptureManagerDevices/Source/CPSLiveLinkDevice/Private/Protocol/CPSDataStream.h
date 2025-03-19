// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ExportClient/ExportClient.h"

namespace UE::CaptureManager {

class FCPSDataStream : public UE::CaptureManager::FBaseStream
{
public:
	using FData = TArray<uint8>;

	DECLARE_DELEGATE_TwoParams(FFileExportFinished, const FString& InTakeName, UE::CaptureManager::TProtocolResult<FData> InDataResult);

	FCPSDataStream(FFileExportFinished InFileExportFinished);

	bool StartFile(const FString& InTakeName, const FString& InFileName) override;
	bool ProcessData(const FString& InTakeName, const FString& InFileName, const TConstArrayView<uint8>& InData) override;
	bool FinishFile(const FString& InTakeName, const FString& InFileName, const TStaticArray<uint8, 16>& InHash) override;

	void Finalize(UE::CaptureManager::TProtocolResult<void> InResult) override;

private:

	FData Data;
	FFileExportFinished FileExportFinished;
};

}