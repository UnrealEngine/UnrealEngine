// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/Platform.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

// TraceServices
#include "Insights/MemoryProfiler/ViewModels/MemAllocTable.h"
#include "TraceServices/Model/AllocationsProvider.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Callstack.h"

// Standard Library
#include <limits>

// Forward Declarations
class IFileHandle;
namespace TraceServices
{
	class FMetadataSchema;
	class IDefinitionProvider;
	class IMetadataProvider;
}


namespace UE::Insights::MemoryProfiler
{
struct FExportMemoryLeakSnapshotParams;
class FMemoryExporter
{
private:
	static constexpr int32 StringBuilderBufferSize = 64 * 1024;
public:
	/**
	* The list of parameters to run memory leak snapshot
	*/
	struct FExportMemoryLeakSnapshotParams
	{
		FString OutputPathName;
		FString Columns;
		double TimeA, TimeB, TimeC;
		int32 MaxResults;
	};
	// Just like TimeExporter.h, we created a writer class
	// Why not UTF8?: SMemAllocTableTreeView.cpp uses UTF16 and decided to comply with the standard. 
	// We made it public though, so other future cmd line exporters can use this helper
	class FUtf16Writer
	{
	public:
		FUtf16Writer(IFileHandle* InFileHandle, bool bIsCSV)
			: FileHandle(InFileHandle)
			, Separator(bIsCSV ? UTF16CHAR(',') : UTF16CHAR('\t'))
		{
			check(FileHandle);
			WriteBOM();
		}

		~FUtf16Writer() = default;

		TStringBuilder<StringBuilderBufferSize>& GetStringBuilder() { return StringBuilder; }
		UTF16CHAR GetSeparator() const { return Separator; }
		UTF16CHAR GetLineEnd() const { return UTF16CHAR('\n'); }

		void AppendSeparator()
		{
			StringBuilder.AppendChar(Separator);
		}

		void AppendLineEnd()
		{
			StringBuilder.AppendChar(UTF16CHAR('\n'));
			WriteStringBuilder(StringBuilderBufferSize - 1024);
		}

		void AppendString(const TCHAR* InString);
		void Append(const FString& InString);

		void Flush()
		{
			WriteStringBuilder(0);
		}

	private:
		void WriteBOM();
		void WriteStringBuilder(int32 CacheLen);

	private:
		IFileHandle* FileHandle;
		TStringBuilder<StringBuilderBufferSize> StringBuilder;
		UTF16CHAR Separator;

	};

private:
	//////////////////////////////////////////////////////////////////////
	// Utilities
	void ExportMemorySnapshot_InitColumns();
	bool QueryAllocations(
		const FExportMemoryLeakSnapshotParams& Params,
		TArray<const TraceServices::IAllocationsProvider::FAllocation*>& OutAllocations);
	bool WriteSnapshotCSV(const FString& FilePath,
		const TArray<const TraceServices::IAllocationsProvider::FAllocation*>& Allocations,
		const TArray<FName>& ExportColumns);
	void MakeExportMemoryLeakSnapshotColumnList(const FString& InColumnsString, TArray<FName>& OutColumnList);
	void InitializeAvailableColumns();
	FString GetTopFunction(const TraceServices::FCallstack* Callstack);
	FString GetTopSourceFile(const TraceServices::FCallstack* Callstack);
	FString FormatCallstackForCSV(const TraceServices::FCallstack* Callstack);
	void WriteColumnValue(FUtf16Writer& Writer, const FName& ColumnId,
		const TraceServices::IAllocationsProvider::FAllocation* Alloc,
		const TraceServices::IAllocationsProvider* AllocationsProvider,
		const TraceServices::FCallstack* AllocCallstack,
		const TraceServices::FCallstack* FreeCallstack,
		const FString& AssetName, const FString& ClassName, const FString& PackageName, uint64 PageSize);
	void ExtractMetadata(const TraceServices::IAllocationsProvider::FAllocation* Allocation, 
		uint16 AssetMetadataType,
		const TraceServices::IMetadataProvider* MetadataProvider,
		const TraceServices::FMetadataSchema* MetadataSchema,
		const TraceServices::IDefinitionProvider* DefinitionProvider,
		FString& OutAssetName, FString& OutClassName, FString& OutPackageName);


public:
	FMemoryExporter(const TraceServices::IAnalysisSession& InSession);
	virtual ~FMemoryExporter();

	//////////////////////////////////////////////////////////////////////
	// Exporters
	int32 ExportMemoryLeakSnapshotAsText(FExportMemoryLeakSnapshotParams& Params);

	//////////////////////////////////////////////////////////////////////
	// Utilities
	bool FindBookmarkByName(const FString& BookmarkName, double& OutTime) const;

private:
	const TraceServices::IAnalysisSession& Session;

	TArray<FName> AvailableColumns;
	TArray<FName> SnapshotDefaultColumns;
	
	static const FName ExportMemoryLeakSnapshot_AllocCallstack;
	static const FName ExportMemoryLeakSnapshot_FreeCallstack;

	
};
} // namespace UE::Insights::MemoryProfiler

