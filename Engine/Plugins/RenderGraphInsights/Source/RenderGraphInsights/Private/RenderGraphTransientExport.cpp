// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderGraphTransientExport.h"
#include "RenderGraphProvider.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"

namespace UE
{
namespace RenderGraphInsights
{

static const TCHAR* GExportTransientAllocationsCommand = TEXT("RDGInsights.ExportTransientAllocations");

static FString QuoteCsvField(const FString& Field)
{
	return FString::Printf(TEXT("\"%s\""), *Field.Replace(TEXT("\""), TEXT("\"\"")));
}

bool FRenderGraphTransientExport::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
	if (!FParse::Command(&Cmd, GExportTransientAllocationsCommand))
	{
		return false;
	}

	const FString CsvPath = FString(Cmd).TrimStartAndEnd().TrimQuotes();

	if (CsvPath.IsEmpty())
	{
		Ar.Logf(TEXT("Usage: %s <CsvPath>"), GExportTransientAllocationsCommand);
		return true;
	}

	const TSharedPtr<const TraceServices::IAnalysisSession> Session = FModuleManager::GetModuleChecked<IUnrealInsightsModule>("TraceInsights").GetAnalysisSession();

	if (!Session)
	{
		Ar.Logf(TEXT("%s: no analysis session."), GExportTransientAllocationsCommand);
		return true;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
	const FRenderGraphProvider* Provider = Session->ReadProvider<FRenderGraphProvider>(FRenderGraphProvider::ProviderName);

	if (!Provider)
	{
		Ar.Logf(TEXT("%s: the session has no render graph data."), GExportTransientAllocationsCommand);
		return true;
	}

	FString Csv = TEXT("GraphIndex,GraphName,GraphStartTime,Kind,Name,SizeInBytes,CacheHit,AcquirePass,AcquirePassName,DiscardPass,DiscardPassName,MemoryRange,OffsetMin,OffsetMax\n");
	uint32 GraphIndex = 0;
	uint32 NumRows = 0;

	const auto AppendResource = [&](const FGraphPacket& Graph, const TCHAR* Kind, const FResourcePacket& Resource)
	{
		if (!Resource.bTransient)
		{
			return;
		}

		const auto GetPassIndexAndName = [&Graph](FRDGPassHandle Handle)
		{
			if (!Handle.IsValid())
			{
				return TPair<int32, FString>(-1, FString());
			}

			return TPair<int32, FString>(int32(Handle.GetIndex()), QuoteCsvField(Graph.GetPass(Handle)->Name));
		};

		const TPair<int32, FString> AcquirePass = GetPassIndexAndName(Resource.TransientAcquirePass);
		const TPair<int32, FString> DiscardPass = GetPassIndexAndName(Resource.TransientDiscardPass);
		const FString GraphName = QuoteCsvField(Graph.Name);
		const FString ResourceName = QuoteCsvField(Resource.Name);

		for (const FRHITransientAllocationStats::FAllocation& Allocation : Resource.TransientAllocations)
		{
			Csv.Appendf(TEXT("%u,%s,%.6f,%s,%s,%llu,%d,%d,%s,%d,%s,%u,%llu,%llu\n"),
				GraphIndex,
				*GraphName,
				Graph.StartTime,
				Kind,
				*ResourceName,
				Resource.SizeInBytes,
				Resource.bTransientCacheHit ? 1 : 0,
				AcquirePass.Key,
				*AcquirePass.Value,
				DiscardPass.Key,
				*DiscardPass.Value,
				uint32(Allocation.MemoryRangeIndex),
				uint64(Allocation.OffsetMin),
				uint64(Allocation.OffsetMax));

			++NumRows;
		}
	};

	Provider->GetGraphTimeline().EnumerateEvents(0.0, TNumericLimits<double>::Max(),
		[&](double GraphStartTime, double GraphEndTime, uint32 Depth, const TSharedPtr<FGraphPacket>& Graph)
	{
		for (const FTexturePacket& Texture : Graph->Textures)
		{
			AppendResource(*Graph, TEXT("Texture"), Texture);
		}

		for (const FBufferPacket& Buffer : Graph->Buffers)
		{
			AppendResource(*Graph, TEXT("Buffer"), Buffer);
		}

		++GraphIndex;
		return TraceServices::EEventEnumerate::Continue;
	});

	if (!FFileHelper::SaveStringToFile(Csv, *CsvPath))
	{
		Ar.Logf(TEXT("%s: failed to write %s."), GExportTransientAllocationsCommand, *CsvPath);
		return true;
	}

	Ar.Logf(TEXT("%s: %u graphs, %u allocations written to %s."), GExportTransientAllocationsCommand, GraphIndex, NumRows, *CsvPath);
	return true;
}

} //namespace RenderGraphInsights
} //namespace UE
