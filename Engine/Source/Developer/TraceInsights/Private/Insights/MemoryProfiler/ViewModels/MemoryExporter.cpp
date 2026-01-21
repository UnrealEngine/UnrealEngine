// Copyright Epic Games, Inc. All Rights Reserved.

#include "MemoryExporter.h"

#include "Containers/Map.h"
#include "Containers/StringConv.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Logging/LogMacros.h"

// TraceServices
#include "Common/ProviderLock.h"
#include "TraceServices/Model/AllocationsProvider.h"
#include "TraceServices/Model/Bookmarks.h"
#include "TraceServices/Model/Callstack.h"
#include "TraceServices/Model/Definitions.h"
#include "TraceServices/Model/MetadataProvider.h"
#include "TraceServices/Model/Strings.h"


DEFINE_LOG_CATEGORY_STATIC(LogMemoryLeakSnapshot, Log, All);

namespace UE::Insights::MemoryProfiler
{
	///////////////////////////////////////////////////////////////////////////////////////////////////
	// FMemoryExporter
	////////////////////////////////////////////////////////////////////////////////////////////////////

	FMemoryExporter::FMemoryExporter(const TraceServices::IAnalysisSession& InSession)
		: Session(InSession)
	{
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	FMemoryExporter::~FMemoryExporter()
	{
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	const FName FMemoryExporter::ExportMemoryLeakSnapshot_AllocCallstack("AllocCallstack");
	const FName FMemoryExporter::ExportMemoryLeakSnapshot_FreeCallstack("FreeCallstack");
	
	////////////////////////////////////////////////////////////////////////////////////////////////////

	void FMemoryExporter::ExportMemorySnapshot_InitColumns()
	{
		InitializeAvailableColumns();
		if (SnapshotDefaultColumns.IsEmpty())
		{
			SnapshotDefaultColumns = AvailableColumns;
		}
	}

	void FMemoryExporter::InitializeAvailableColumns()
	{
		if (!AvailableColumns.IsEmpty())
		{
			return;
		}

		AvailableColumns.Add(FMemAllocTableColumns::StartEventIndexColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::EndEventIndexColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::EventDistanceColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::StartTimeColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::EndTimeColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::DurationColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::AddressColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::MemoryPageColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::SizeColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::TagColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::AssetColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::ClassNameColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::PackageColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::AllocThreadColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::FreeThreadColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::AllocFunctionColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::FreeFunctionColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::AllocSourceFileColumnId);
		AvailableColumns.Add(FMemAllocTableColumns::FreeSourceFileColumnId);
		AvailableColumns.Add(ExportMemoryLeakSnapshot_AllocCallstack);
		AvailableColumns.Add(ExportMemoryLeakSnapshot_FreeCallstack);
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Copying the way TimingExporter generate the columns. 
	// We need this function now to support handling specific columns
	void FMemoryExporter::MakeExportMemoryLeakSnapshotColumnList(const FString& InColumnsString, TArray<FName>& OutColumnList)
	{
		InitializeAvailableColumns();

		TArray<FString> Columns;
		InColumnsString.ParseIntoArray(Columns, TEXT(","), true);

		// Provide some hints of malformed list of columns (the white space case)
		if (InColumnsString.StartsWith(TEXT(",")) || InColumnsString.EndsWith(TEXT(",")))
		{
			UE_LOG(LogMemoryLeakSnapshot, Warning, TEXT("Column list has leading/trailing comma: '%s'"), *InColumnsString);
			UE_LOG(LogMemoryLeakSnapshot, Warning, 
				TEXT("Check you didn't separate the list of columns with white spaces or remove extra commas."));
		}

		for (const FString& ColumnWildcard : Columns)
		{
			FName ColumnName(*ColumnWildcard);
			if (AvailableColumns.Contains(ColumnName))
			{
				OutColumnList.Add(ColumnName);
			}
			else
			{
				for (const FName& Column : AvailableColumns)
				{
					if (Column.GetPlainNameString().MatchesWildcard(ColumnWildcard))
					{
						OutColumnList.Add(Column);
					}
				}
			}
		}
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	int32 FMemoryExporter::ExportMemoryLeakSnapshotAsText(FExportMemoryLeakSnapshotParams& Params)
	{
		UE_LOG(LogMemoryLeakSnapshot, Log, TEXT("Memory Leak Exporter Started"));
		UE_LOG(LogMemoryLeakSnapshot, Log, TEXT("Output CSV file will be saved at: %s"), *Params.OutputPathName);
		UE_LOG(LogMemoryLeakSnapshot, Log, TEXT("Memory Leak Analysis Times: A=%.2f, B=%.2f, C=%.2f"), Params.TimeA, Params.TimeB, Params.TimeC);

		UE_LOG(LogMemoryLeakSnapshot, Log, TEXT("Querying allocations..."));
		TArray<const TraceServices::IAllocationsProvider::FAllocation*> Allocations;
		if (!QueryAllocations(Params, Allocations))
		{
			UE_LOG(LogMemoryLeakSnapshot, Error, TEXT("Failed to query allocations"));
			return -1;
		}
		UE_LOG(LogMemoryLeakSnapshot, Log, TEXT("Found %d allocations"), Allocations.Num());

		// Determine what columns to export
		TArray<FName> ExportColumns;
		if (Params.Columns.IsEmpty())
		{
			ExportMemorySnapshot_InitColumns();
			ExportColumns = SnapshotDefaultColumns;
			UE_LOG(LogMemoryLeakSnapshot, Log, TEXT("Using all %d columns available by default"), ExportColumns.Num());
		}
		else
		{
			MakeExportMemoryLeakSnapshotColumnList(Params.Columns, ExportColumns);
			UE_LOG(LogMemoryLeakSnapshot, Log, TEXT("Using the %d columns passed in -Columns: %s"),
				ExportColumns.Num(), *Params.Columns);
		}
		
		// Adding limits just in case user needs for investigation
		if (Params.MaxResults > 0 && Allocations.Num() > Params.MaxResults)
		{
			Allocations.SetNum(Params.MaxResults);
			UE_LOG(LogMemoryLeakSnapshot, Log, TEXT("Export limited by the user to %d allocations"), Params.MaxResults);
		}

		// Write the CSV export
		if (!WriteSnapshotCSV(Params.OutputPathName, Allocations, ExportColumns))
		{
			UE_LOG(LogMemoryLeakSnapshot, Error, TEXT("Failed to write CSV"));
			return -1;
		}


		return Allocations.Num();
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	bool FMemoryExporter::QueryAllocations(const FExportMemoryLeakSnapshotParams& Params, TArray<const TraceServices::IAllocationsProvider::FAllocation*>& OutAllocations)
	{
		// Initialize required reading scope for sessions and providers

		TraceServices::FAnalysisSessionReadScope SessionReadScope(Session);
		const TraceServices::IAllocationsProvider* AllocationsProvider = TraceServices::ReadAllocationsProvider(Session);
		if (!AllocationsProvider)
		{
			UE_LOG(LogMemoryLeakSnapshot, Error, TEXT("Nullptr: AllocationsProvider not available"));
			return false;
		}
		TraceServices::FProviderReadScopeLock ProviderReadLock(*AllocationsProvider);
		if (!AllocationsProvider->IsInitialized())
		{
			UE_LOG(LogMemoryLeakSnapshot, Error, TEXT("AllocationsProvider exists but not initialized"));
			return false;
		}

		// Setup the query for memory leaks (AaBCf: It's one of the options from the Investigation tab in the UI)
		TraceServices::IAllocationsProvider::FQueryParams QueryParams;
		QueryParams.Rule = TraceServices::IAllocationsProvider::EQueryRule::AaBCf;
		QueryParams.TimeA = Params.TimeA;
		QueryParams.TimeB = Params.TimeB;
		QueryParams.TimeC = Params.TimeC;
		QueryParams.TimeD = 0.0;

		// Start the query and poll results. The API is asynchronous and we have to collect results in batches from it's queue.
		TraceServices::IAllocationsProvider::FQueryHandle QueryHandle = AllocationsProvider->StartQuery(QueryParams);
		
		TraceServices::IAllocationsProvider::FQueryStatus Status;
		int BatchCount = 0;
		do
		{
			Status = AllocationsProvider->PollQuery(QueryHandle);
			if (Status.Status == TraceServices::IAllocationsProvider::EQueryStatus::Available)
			{
				TraceServices::IAllocationsProvider::FQueryResult Result = Status.NextResult();
				if (Result)
				{
					const int NumAllocations = Result->Num();
					UE_LOG(LogMemoryLeakSnapshot, Log, TEXT("Batch %d: %d allocations"), BatchCount, NumAllocations);
					for (int i = 0; i < NumAllocations; ++i)
					{
						OutAllocations.Add(Result->Get(i));
					}
				}
			}

			++BatchCount;

			// Handle time out with an arbitrarily big number for BatchCount
			if (BatchCount > 10000)
			{
				UE_LOG(LogMemoryLeakSnapshot, Error, TEXT("Query timeout after %d batches iterated"), BatchCount);
				AllocationsProvider->CancelQuery(QueryHandle);
				return false;
			}

			// To save some cpu
			FPlatformProcess::Sleep(0.001f);
		} while (Status.Status != TraceServices::IAllocationsProvider::EQueryStatus::Done);


		return true;
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// This function appends in buffer in real time, because query may retrieve millions of allocations
	// TODO: Evaluate using a Function table to avoid so many if/else if per row
	void FMemoryExporter::WriteColumnValue(FUtf16Writer& Writer, const FName& ColumnId, 
		const TraceServices::IAllocationsProvider::FAllocation* Alloc, 
		const TraceServices::IAllocationsProvider* AllocationsProvider, 
		const TraceServices::FCallstack* AllocCallstack, 
		const TraceServices::FCallstack* FreeCallstack, 
		const FString& AssetName, const FString& ClassName, const FString& PackageName, uint64 PageSize)
	{
		const uint32 MaxEventIndex = TNumericLimits<uint32>::Max();
		if (ColumnId == FMemAllocTableColumns::StartEventIndexColumnId)
		{
			Writer.Append(LexToString(Alloc->GetStartEventIndex()));
		}
		else if (ColumnId == FMemAllocTableColumns::EndEventIndexColumnId)
		{
			Writer.Append(LexToString(Alloc->GetEndEventIndex()));
		}
		else if (ColumnId == FMemAllocTableColumns::EventDistanceColumnId)
		{
			const uint32 StartEventIndex = Alloc->GetStartEventIndex();
			const uint32 EndEventIndex = Alloc->GetEndEventIndex();
			const uint32 EventDistance = (EndEventIndex == MaxEventIndex) ? MaxEventIndex :
				(EndEventIndex - StartEventIndex);
			Writer.Append(LexToString(EventDistance));
		}
		else if (ColumnId == FMemAllocTableColumns::StartTimeColumnId)
		{
			Writer.Append(LexToString(Alloc->GetStartTime()));
		}
		else if (ColumnId == FMemAllocTableColumns::EndTimeColumnId)
		{
			const uint32 EndEventIndex = Alloc->GetEndEventIndex();
			if (EndEventIndex == MaxEventIndex)
			{
				Writer.AppendString(TEXT("inf"));
			}
			else
			{
				Writer.Append(LexToString(Alloc->GetEndTime()));
			}
		}
		else if (ColumnId == FMemAllocTableColumns::DurationColumnId)
		{
			const uint32 EndEventIndex = Alloc->GetEndEventIndex();
			if (EndEventIndex == MaxEventIndex)
			{
				Writer.AppendString(TEXT("inf"));
			}
			else
			{
				Writer.Append(LexToString(Alloc->GetEndTime() - Alloc->GetStartTime()));
			}
		}
		else if (ColumnId == FMemAllocTableColumns::AddressColumnId)
		{
			Writer.Append(LexToString(Alloc->GetAddress()));
		}
		else if (ColumnId == FMemAllocTableColumns::MemoryPageColumnId)
		{
			Writer.Append(LexToString(Alloc->GetAddress() / PageSize));
		}
		else if (ColumnId == FMemAllocTableColumns::SizeColumnId)
		{
			Writer.Append(LexToString(Alloc->GetSize()));
		}
		else if (ColumnId == FMemAllocTableColumns::TagColumnId)
		{
			const TCHAR* LLMTagPath = AllocationsProvider->GetTagFullPath(Alloc->GetTag());
			Writer.AppendString(LLMTagPath ? LLMTagPath : TEXT(""));
		}
		else if (ColumnId == FMemAllocTableColumns::AssetColumnId)
		{
			Writer.AppendString(*AssetName);
		}
		else if (ColumnId == FMemAllocTableColumns::ClassNameColumnId)
		{
			Writer.AppendString(*ClassName);
		}
		else if (ColumnId == FMemAllocTableColumns::PackageColumnId)
		{
			Writer.AppendString(*PackageName);
		}
		else if (ColumnId == FMemAllocTableColumns::AllocThreadColumnId)
		{
			Writer.Append(LexToString(Alloc->GetAllocThreadId()));
		}
		else if (ColumnId == FMemAllocTableColumns::FreeThreadColumnId)
		{
			Writer.Append(LexToString(Alloc->GetFreeThreadId()));
		}
		else if (ColumnId == FMemAllocTableColumns::AllocFunctionColumnId)
		{
			Writer.AppendString(*GetTopFunction(AllocCallstack));
		}
		else if (ColumnId == FMemAllocTableColumns::FreeFunctionColumnId)
		{
			Writer.AppendString(*GetTopFunction(FreeCallstack));
		}
		else if (ColumnId == FMemAllocTableColumns::AllocSourceFileColumnId)
		{
			Writer.AppendString(*GetTopSourceFile(AllocCallstack));
		}
		else if (ColumnId == FMemAllocTableColumns::FreeSourceFileColumnId)
		{
			Writer.AppendString(*GetTopSourceFile(FreeCallstack));
		}
		else if (ColumnId == ExportMemoryLeakSnapshot_AllocCallstack)
		{
			Writer.AppendString(*FormatCallstackForCSV(AllocCallstack));
		}
		else if (ColumnId == ExportMemoryLeakSnapshot_FreeCallstack)
		{
			Writer.AppendString(*FormatCallstackForCSV(FreeCallstack));
		}
		else
		{
			Writer.AppendString(TEXT(""));
		}
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////


	void FMemoryExporter::ExtractMetadata(const TraceServices::IAllocationsProvider::FAllocation* Allocation,
		uint16 AssetMetadataType,
		const TraceServices::IMetadataProvider* MetadataProvider,
		const TraceServices::FMetadataSchema* MetadataSchema,
		const TraceServices::IDefinitionProvider* DefinitionProvider,
		FString& OutAssetName, FString& OutClassName, FString& OutPackageName)
	{
		const uint32 MetadataId = Allocation->GetMetadataId();
		if (MetadataId != TraceServices::IMetadataProvider::InvalidMetadataId &&
			MetadataProvider && DefinitionProvider && MetadataSchema)
		{
			TraceServices::FProviderReadScopeLock MetadataProviderReadLock(*MetadataProvider);
			TraceServices::FProviderReadScopeLock DefinitionProviderReadLock(*DefinitionProvider);

			MetadataProvider->EnumerateMetadata(Allocation->GetAllocThreadId(), MetadataId,
				[AssetMetadataType, MetadataSchema, &OutAssetName, &OutClassName, &OutPackageName, DefinitionProvider]
			(uint32 StackDepth, uint16 Type, const void* Data, uint32 Size) -> bool
				{
					if (Type == AssetMetadataType)
					{
						const auto Reader = MetadataSchema->Reader();

						// Asset Name
						const auto AssetNameRef = Reader.GetValueAs<UE::Trace::FEventRef32>((uint8*)Data, 0);
						const auto AssetNameDef = DefinitionProvider->Get<TraceServices::FStringDefinition>(*AssetNameRef);
						if (AssetNameDef)
						{
							OutAssetName = FString(AssetNameDef->Display);
						}

						// Class Name
						const auto ClassNameRef = Reader.GetValueAs<UE::Trace::FEventRef32>((uint8*)Data, 1);
						const auto ClassNameDef = DefinitionProvider->Get<TraceServices::FStringDefinition>(*ClassNameRef);
						if (ClassNameDef)
						{
							OutClassName = FString(ClassNameDef->Display);
						}

						// Package Name
						const auto PackageNameRef = Reader.GetValueAs<UE::Trace::FEventRef32>((uint8*)Data, 2);
						const auto PackageNameDef = DefinitionProvider->Get<TraceServices::FStringDefinition>(*PackageNameRef);
						if (PackageNameDef)
						{
							OutPackageName = FString(PackageNameDef->Display);
						}

						return false;
					}
					return true;
				});
		}
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	bool FMemoryExporter::WriteSnapshotCSV(const FString& FilePath, 
		const TArray<const TraceServices::IAllocationsProvider::FAllocation*>& Allocations,
		const TArray<FName>& ExportColumns)
	{
		// Deal with sessions and providers first
		TraceServices::FAnalysisSessionReadScope SessionReadScope(Session);
		const TraceServices::IAllocationsProvider* AllocationsProvider = TraceServices::ReadAllocationsProvider(Session);
		const TraceServices::ICallstacksProvider* CallstacksProvider = TraceServices::ReadCallstacksProvider(Session);
		const TraceServices::IMetadataProvider* MetadataProvider = TraceServices::ReadMetadataProvider(Session);
		const TraceServices::IDefinitionProvider* DefinitionProvider = TraceServices::ReadDefinitionProvider(Session);
		if (!AllocationsProvider)
		{
			UE_LOG(LogMemoryLeakSnapshot, Error, TEXT("AllocationsProvider not available"));
			return false;
		}
		TraceServices::FProviderReadScopeLock AllocProviderLock(*AllocationsProvider);


		// User requires data for Asset/Class/Package extraction. Setting up the Metadata schema here
		uint16 AssetMetadataType = TraceServices::IMetadataProvider::InvalidMetadataType;
		const TraceServices::FMetadataSchema* MetadataSchema = nullptr;
		if (MetadataProvider)
		{
			TraceServices::FProviderReadScopeLock MetadataProviderLock(*MetadataProvider);
			AssetMetadataType = MetadataProvider->GetRegisteredMetadataType(TEXT("Asset"));
			if (AssetMetadataType != TraceServices::IMetadataProvider::InvalidMetadataType)
			{
				MetadataSchema = MetadataProvider->GetRegisteredMetadataSchema(AssetMetadataType);
			}
			else
			{
				// If Asset metadata type not found, disable metadata provider
				MetadataProvider = nullptr;
			}
		}


		// Building the CSV data
		TUniquePtr<IFileHandle> FileHandle(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*FilePath));
		if (!FileHandle)
		{
			UE_LOG(LogMemoryLeakSnapshot, Error, TEXT("Failed to open file for writing: %s"), *FilePath);
			return false;
		}
		bool bIsCSV = FilePath.EndsWith(TEXT(".csv"));
		FUtf16Writer Writer(FileHandle.Get(), bIsCSV);

		// Write header - Generic support for N ExportColumns
		for (int32 i = 0; i < ExportColumns.Num(); i++)
		{
			Writer.Append(ExportColumns[i].ToString());
			if (i < ExportColumns.Num() - 1)
			{
				Writer.AppendSeparator();
			}
		}
		Writer.AppendLineEnd();

		// Write values
		const uint32 MaxEventIndex = TNumericLimits<uint32>::Max();
		const uint64 PageSize = 65536;
		for (const TraceServices::IAllocationsProvider::FAllocation* Alloc : Allocations)
		{
			// Resolve callstacks
			const TraceServices::FCallstack* AllocCallstack = nullptr;
			const TraceServices::FCallstack* FreeCallstack = nullptr;
			if (CallstacksProvider)
			{
				AllocCallstack = CallstacksProvider->GetCallstack(Alloc->GetAllocCallstackId());
				FreeCallstack = CallstacksProvider->GetCallstack(Alloc->GetFreeCallstackId());
			}

			// Resolve Metadata
			FString AssetName;
			FString ClassName;
			FString PackageName;
			ExtractMetadata(Alloc, AssetMetadataType, MetadataProvider, MetadataSchema, DefinitionProvider,
				AssetName, ClassName, PackageName);

			// Writing Values - Generic
			for (int32 i = 0; i < ExportColumns.Num(); ++i)
			{
				WriteColumnValue(Writer, ExportColumns[i], Alloc, AllocationsProvider, AllocCallstack, FreeCallstack,
					AssetName, ClassName, PackageName, PageSize);
				if (i < ExportColumns.Num() - 1)
				{
					Writer.AppendSeparator();
				}
			}
			Writer.AppendLineEnd();
		}

		Writer.Flush();
		UE_LOG(LogMemoryLeakSnapshot, Log, TEXT("Written %d rows to %s"), Allocations.Num(), *FilePath);
		return true;
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	FString FMemoryExporter::GetTopFunction(const TraceServices::FCallstack* Callstack)
	{
		if (!Callstack || Callstack->IsEmpty())
		{
			return TEXT("No Callstack Recorded");
		}

		const TraceServices::FStackFrame* Frame = Callstack->Frame(0);
		if (Frame && Frame->Symbol)
		{
			TStringBuilder<512> Builder;
			if (Frame->Symbol->Module)
			{
				Builder.Append(Frame->Symbol->Module);
				Builder.Append(TEXT("!"));
			}
			if (Frame->Symbol->Name)
			{
				Builder.Append(Frame->Symbol->Name);
			}
			else
			{
				Builder.Append(TEXT("0x"));
				Builder.Append(LexToString(Frame->Addr));
			}
			return Builder.ToString();
		}

		return TEXT("No Callstack Recorded");
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	FString FMemoryExporter::GetTopSourceFile(const TraceServices::FCallstack* Callstack)
	{
		if (!Callstack || Callstack->IsEmpty())
		{
			return TEXT("No Callstack Recorded");
		}

		const TraceServices::FStackFrame* Frame = Callstack->Frame(0);
		if (Frame && Frame->Symbol && Frame->Symbol->File)
		{
			return FString(Frame->Symbol->File);
		}

		return TEXT("No Callstack Recorded");
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	FString FMemoryExporter::FormatCallstackForCSV(const TraceServices::FCallstack* Callstack)
	{
		if (!Callstack || Callstack->IsEmpty())
		{
			return TEXT("No Callstack Recorded");
		}

		TStringBuilder<4096> Builder;
		const uint32 NumFrames = Callstack->Num();
		check(NumFrames < 256);

		for (uint8 i = 0; i < NumFrames; ++i)
		{
			const TraceServices::FStackFrame* Frame = Callstack->Frame(i);
			if (Frame && Frame->Symbol)
			{
				if (i > 0)
				{
					Builder.Append(TEXT("/"));
				}

				// Module!Function format
				if (Frame->Symbol->Module)
				{
					Builder.Append(Frame->Symbol->Module);
					Builder.Append(TEXT("!"));
				}
				if (Frame->Symbol->Name)
				{
					Builder.Append(Frame->Symbol->Name);
				}
				else
				{
					// Address if no symbol name
					Builder.Append(TEXT("0x"));
					Builder.Append(LexToString(Frame->Addr));
				}
			}
		}

		if (Builder.Len() == 0)
		{
			return TEXT("No Callstack Recorded");
		}

		return Builder.ToString();
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	bool FMemoryExporter::FindBookmarkByName(const FString& BookmarkName, double& OutTime) const
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(Session);
		const TraceServices::IBookmarkProvider& BookmarkProvider = TraceServices::ReadBookmarkProvider(Session);
		const uint64 TotalBookmarks = BookmarkProvider.GetBookmarkCount();
		if (TotalBookmarks == 0)
		{
			UE_LOG(LogMemoryLeakSnapshot, Warning, TEXT("No bookmarks found in trace"));
			return false;
		}
		
		bool BookmarkExists = false;
		BookmarkProvider.EnumerateBookmarks(
			0.0,
			TNumericLimits<double>::Max(),
			[&BookmarkName, &OutTime, &BookmarkExists](const TraceServices::FBookmark& Bookmark)
			{
				if (Bookmark.Text && FCString::Strcmp(Bookmark.Text, *BookmarkName) == 0)
				{
					OutTime = Bookmark.Time;
					BookmarkExists = true;
				}
			});

		if (BookmarkExists)
		{
			UE_LOG(LogMemoryLeakSnapshot, Log, TEXT("Found bookmark '%s' at time %.3f"), *BookmarkName, OutTime);
		}
		else
		{
			UE_LOG(LogMemoryLeakSnapshot, Warning, TEXT("Bookmark '%s' not found"), *BookmarkName);
		}

		return BookmarkExists;
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	void FMemoryExporter::FUtf16Writer::WriteBOM()
	{
		UTF16CHAR BOM = UNICODE_BOM;
		FileHandle->Write((uint8*)&BOM, sizeof(UTF16CHAR));
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	void FMemoryExporter::FUtf16Writer::WriteStringBuilder(int32 CacheLen)
	{
		if (StringBuilder.Len() > CacheLen)
		{
			FTCHARToUTF16 UTF16String(StringBuilder.ToString(), StringBuilder.Len());
			FileHandle->Write((const uint8*)UTF16String.Get(), UTF16String.Length() * sizeof(UTF16CHAR));
			StringBuilder.Reset();
		}
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	void FMemoryExporter::FUtf16Writer::AppendString(const TCHAR* Str)
	{
		if (Str == nullptr || Str[0] == TCHAR('\0'))
		{
			// nothing to append
		}
		else if (FCString::Strchr(Str, TCHAR(Separator)) != nullptr)
		{
			if (FCString::Strchr(Str, TEXT('\"')) != nullptr)
			{
				FString String = Str;
				String.ReplaceInline(TEXT("\""), TEXT("\"\""));
				String = FString::Printf(TEXT("\"%s\""), *String);
				FTCHARToUTF16 UTF16String(*String);
				StringBuilder.Append(UTF16String.Get(), UTF16String.Length());
			}
			else
			{
				FString String = FString::Printf(TEXT("\"%s\""), Str);
				FTCHARToUTF16 UTF16String(*String);
				StringBuilder.Append(UTF16String.Get(), UTF16String.Length());
			}
		}
		else
		{
			FTCHARToUTF16 UTF16String(Str);
			StringBuilder.Append(UTF16String.Get(), UTF16String.Length());
		}
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////

	void FMemoryExporter::FUtf16Writer::Append(const FString& InString)
	{
		FTCHARToUTF16 UTF16String(*InString, InString.Len());
		StringBuilder.Append(UTF16String.Get(), UTF16String.Length());
	}

}