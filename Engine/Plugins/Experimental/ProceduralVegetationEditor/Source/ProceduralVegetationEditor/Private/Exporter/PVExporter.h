// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Exporter/PVExportEntry.h"

#include "Logging/TokenizedMessage.h"

class UProceduralVegetation;

class FPVExporter
{
	struct FScopedMessages
	{
		TSharedRef<FTokenizedMessage> Error(const FText& ErrorMsg);
		TSharedRef<FTokenizedMessage> Warning(const FText& ErrorMsg);
		TSharedRef<FTokenizedMessage> Info(const FText& ErrorMsg);

		~FScopedMessages();

	private:
		bool ContainsErrors() const;

		TArray<TSharedRef<FTokenizedMessage>> Messages;
	};

public:
	FPVExporter(TObjectPtr<UProceduralVegetation> InProceduralVegetation, const TArray<TObjectPtr<UPVExportEntry>>& InExportEntries);

	bool Export();

private:
	bool ValidateExportEntries();
	bool ShouldOverwriteAssets();

private:
	TObjectPtr<UProceduralVegetation> ProceduralVegetation = nullptr;

	TArray<TObjectPtr<UPVExportEntry>> ExportEntries;

	FScopedMessages Messages;
};
