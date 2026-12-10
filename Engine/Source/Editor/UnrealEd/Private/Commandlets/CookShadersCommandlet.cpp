// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Commandlets/CookShadersCommandlet.h"

#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Misc/FileHelper.h"
#include "SceneTypes.h"
#include "ShaderCompiler.h"
#include "ShaderSymbolExport.h"
#include "ShaderSymbolsInfo.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"
#include "VertexFactory.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CookShadersCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogCookShadersCommandlet, Log, All);

// Examples
// UnrealEditor-Cmd.exe <proj> -run=CookShaders -targetPlatform=<platform> -infoFile=D:\ShaderSymbols\ShaderSymbols.info -ShaderSymbolsExport=D:\ShaderSymbols\Out -filter=Mannequin
// UnrealEditor-Cmd.exe <proj> -run=CookShaders -targetPlatform=<platform> -infoFile=D:\ShaderSymbols\ShaderSymbols.info -ShaderSymbolsExport=D:\ShaderSymbols\Out -filter=00FB89F127D2DC10 -noglobals
// UnrealEditor-Cmd.exe <proj> -run=CookShaders -targetPlatform=<platform> -ShaderSymbolsExport=D:\ShaderSymbols\Out -material=M_UI_Base_BordersAndButtons
//
// Use -dpcvars="r.Shaders.Symbols=1" to force on symbols writing from the commandline, you can also edit the appropriate [Platform]Engine.ini and uncomment or add "r.Shaders.Symbols=1", especially if you want symbols enabled longer term for that specific platform.
// To produce a new ShaderSymbols.info file, edit the cvar.Shaders.SymbolsInfo = 1 in the [Platform]Engine.ini.

namespace CookShadersCommandlet {

	static const TCHAR* GlobalName = TEXT("Global");
	static const TCHAR* NiagaraShaderTypeName = TEXT("FNiagaraShader");

	// Debug groups in a ShaderSymbols.info file have one of these shapes (segments separated by '/'):
	//   Global/<ShaderType>/<Permutation>
	//   <Material>_<ShaderMapIdHash>/<Quality>/[<Pipeline>/][<VertexFactory>/]<ShaderType>/<Permutation>
	//   <NiagaraSystem>/<Emitter>/<ScriptUsage>/FNiagaraShader/<Permutation>
	//   <Kernel>/FComputeKernelShader/<Permutation>                                  (not supported)
	// With r.DumpShaderDebugShortNames the cook shortens every segment, so type segments are mapped back to
	// registered type names through FDebugNameResolver before use.
	enum class ERecordType : uint8
	{
		Global,
		Material,
		Niagara,
		Unsupported
	};

	struct FInfoRecord
	{
		FString FileName;
		FString DebugGroup;
		ERecordType Type = ERecordType::Unsupported;
		// Material name without the hash, global shader type name, or Niagara system name.
		FString Name;
		// Hash of the material shader map id, from the first segment. Written with %llx, so it can be shorter than 16 chars.
		FString ShaderMapIdHash;
		EMaterialQualityLevel::Type Quality = EMaterialQualityLevel::Num;
		FString Emitter;
		// Registered shader type names the shader segment denotes. More than one means the shortening collided.
		TArray<FString> ShaderTypeNames;
		// Shader segment as written in the file, for messages.
		FString ShaderSegment;
		FString VertexFactory;
		FString Pipeline;
		int32 Permutation = 0;
		bool bVertexFactoryResolved = true;
		bool bPipelineResolved = true;
	};

	// Maps debug group segments back to registered type names. An exact name matches directly. A shortened
	// name matches through the same shortening GlobalBeginCompileShader applies, so files written with or
	// without r.DumpShaderDebugShortNames both resolve.
	class FDebugNameResolver
	{
	public:
		FDebugNameResolver()
		{
			for (TLinkedList<FShaderType*>::TIterator It(FShaderType::GetTypeList()); It; It.Next())
			{
				ShortShaderTypes.Add(GetShortShaderDebugName(*It), (*It)->GetName());
			}
			for (TLinkedList<FVertexFactoryType*>::TIterator It(FVertexFactoryType::GetTypeList()); It; It.Next())
			{
				ShortVertexFactories.Add(GetShortShaderDebugName(*It), (*It)->GetName());
			}
			for (TLinkedList<FShaderPipelineType*>::TIterator It(FShaderPipelineType::GetTypeList()); It; It.Next())
			{
				ShortPipelines.Add(GetShortShaderDebugName(*It), (*It)->GetName());
			}
		}

		TArray<FString> ResolveShaderTypes(const FString& Segment) const
		{
			TArray<FString> Out;
			if (FShaderType::GetShaderTypeByName(*Segment))
			{
				Out.Add(Segment);
			}
			else
			{
				ShortShaderTypes.MultiFind(Segment, Out);
			}
			return Out;
		}

		bool ResolveVertexFactory(const FString& Segment, FString& OutName) const
		{
			if (FVertexFactoryType::GetVFByName(Segment))
			{
				OutName = Segment;
				return true;
			}
			return ResolveUnique(ShortVertexFactories, Segment, TEXT("vertex factory"), OutName);
		}

		bool ResolvePipeline(const FString& Segment, FString& OutName) const
		{
			if (FShaderPipelineType::GetShaderPipelineTypeByName(Segment))
			{
				OutName = Segment;
				return true;
			}
			return ResolveUnique(ShortPipelines, Segment, TEXT("shader pipeline"), OutName);
		}

	private:
		static bool ResolveUnique(const TMultiMap<FString, FString>& Map, const FString& Segment, const TCHAR* Kind, FString& OutName)
		{
			TArray<FString> Matches;
			Map.MultiFind(Segment, Matches);
			if (Matches.IsEmpty())
			{
				return false;
			}
			if (Matches.Num() > 1)
			{
				UE_LOGF(LogCookShadersCommandlet, Warning, "Shortened %ls name '%ls' matches %d registered types; using '%ls'.", Kind, *Segment, Matches.Num(), *Matches[0]);
			}
			OutName = Matches[0];
			return true;
		}

		TMultiMap<FString, FString> ShortShaderTypes;
		TMultiMap<FString, FString> ShortVertexFactories;
		TMultiMap<FString, FString> ShortPipelines;
	};

	// Splits "M_Name_1a2b3c" into the material name and the shader map id hash. Names without a trailing hex token are left whole.
	static void SplitMaterialSegment(const FString& Segment, FString& OutName, FString& OutHash)
	{
		int32 Underscore = INDEX_NONE;
		if (Segment.FindLastChar(TCHAR('_'), Underscore) && Underscore > 0)
		{
			const FString Tail = Segment.Mid(Underscore + 1);
			bool bHex = Tail.Len() >= 1 && Tail.Len() <= 16;
			for (int32 i = 0; bHex && i < Tail.Len(); ++i)
			{
				bHex = FChar::IsHexDigit(Tail[i]);
			}
			if (bHex)
			{
				OutName = Segment.Left(Underscore);
				OutHash = Tail;
				return;
			}
		}
		OutName = Segment;
		OutHash.Empty();
	}

	struct FParseStats
	{
		TSet<FString> UnresolvedShaderSegments;
		TSet<FString> UnresolvedVertexFactorySegments;
		TSet<FString> UnresolvedPipelineSegments;
		TSet<FString> UnsupportedSegments;
	};

	static bool ParseRecord(const UE::Shaders::Internal::FShaderSymbolInfoEntry& Entry, const FDebugNameResolver& Resolver,
		const TMap<FString, EMaterialQualityLevel::Type>& QualityByName, FParseStats& Stats, FInfoRecord& Record)
	{
		TArray<FString> Segments;
		Entry.DebugInfo.ParseIntoArray(Segments, TEXT("/"));
		if (Segments.Num() < 3)
		{
			return false;
		}

		Record.FileName = Entry.FileName;
		Record.DebugGroup = Entry.DebugInfo;
		Record.Permutation = FCString::Atoi(*Segments.Last());
		Record.ShaderSegment = Segments[Segments.Num() - 2];
		Record.ShaderTypeNames = Resolver.ResolveShaderTypes(Record.ShaderSegment);
		if (Record.ShaderTypeNames.IsEmpty())
		{
			Stats.UnresolvedShaderSegments.Add(Record.ShaderSegment);
		}

		if (Segments[0] == GlobalName)
		{
			Record.Type = ERecordType::Global;
			Record.Name = Record.ShaderTypeNames.IsEmpty() ? Record.ShaderSegment : Record.ShaderTypeNames[0];
		}
		else if (Record.ShaderTypeNames.Contains(NiagaraShaderTypeName))
		{
			Record.Type = ERecordType::Niagara;
			Record.Name = Segments[0];
			Record.Emitter = Segments[1];
		}
		else if (Segments.Num() == 3)
		{
			// Only Global and Niagara shaders have no quality segment; anything else here is a shader kind this commandlet cannot cook.
			Record.Type = ERecordType::Unsupported;
			Record.Name = Segments[0];
			Stats.UnsupportedSegments.Add(Record.ShaderSegment);
		}
		else
		{
			Record.Type = ERecordType::Material;
			SplitMaterialSegment(Segments[0], Record.Name, Record.ShaderMapIdHash);

			if (const EMaterialQualityLevel::Type* Quality = QualityByName.Find(Segments[1]))
			{
				Record.Quality = *Quality;
			}

			// 5 segments: Material/Quality/VF/Type/Permutation. 6 segments add the pipeline before the VF.
			if (Segments.Num() >= 5)
			{
				const FString& VFSegment = Segments[Segments.Num() - 3];
				Record.bVertexFactoryResolved = Resolver.ResolveVertexFactory(VFSegment, Record.VertexFactory);
				if (!Record.bVertexFactoryResolved)
				{
					Stats.UnresolvedVertexFactorySegments.Add(VFSegment);
				}
			}
			if (Segments.Num() == 6)
			{
				const FString& PipelineSegment = Segments[Segments.Num() - 4];
				Record.bPipelineResolved = Resolver.ResolvePipeline(PipelineSegment, Record.Pipeline);
				if (!Record.bPipelineResolved)
				{
					Stats.UnresolvedPipelineSegments.Add(PipelineSegment);
				}
			}
		}
		return true;
	}

	bool LoadAndParse(const FString& Path, const TArray<FString>& Filters, const FDebugNameResolver& Resolver, TArray<FInfoRecord>& OutInfo, FString& OutShaderFormat)
	{
		using namespace UE::Shaders::Internal;

		FString FileContents;
		if (!FFileHelper::LoadFileToString(FileContents, *Path))
		{
			return false;
		}

		TArray<FShaderSymbolInfoEntry> Entries;
		ParseShaderSymbolsInfo(FileContents, Entries, &OutShaderFormat);

		TMap<FString, EMaterialQualityLevel::Type> QualityByName;
		for (int32 q = 0; q <= EMaterialQualityLevel::Num; ++q)
		{
			const EMaterialQualityLevel::Type Quality = static_cast<EMaterialQualityLevel::Type>(q);
			QualityByName.Add(LexToString(Quality), Quality);
		}

		FParseStats Stats;
		for (const FShaderSymbolInfoEntry& Entry : Entries)
		{
			// add to our list if it passes any filter (or there are no filters)
			bool bPassesFilter = Filters.IsEmpty();
			for (const FString& Filter : Filters)
			{
				if (Entry.FileName.Contains(Filter) || Entry.DebugInfo.Contains(Filter))
				{
					bPassesFilter = true;
					break;
				}
			}
			if (!bPassesFilter)
			{
				continue;
			}

			FInfoRecord Record;
			if (ParseRecord(Entry, Resolver, QualityByName, Stats, Record))
			{
				OutInfo.Emplace(MoveTemp(Record));
			}
		}

		auto ReportUnresolved = [](const TSet<FString>& Segments, const TCHAR* What)
		{
			if (!Segments.IsEmpty())
			{
				UE_LOGF(LogCookShadersCommandlet, Warning, "%d %ls segment(s) do not match any registered type and will not be cooked individually: %ls",
					Segments.Num(), What, *FString::Join(Segments, TEXT(", ")));
			}
		};
		ReportUnresolved(Stats.UnresolvedShaderSegments, TEXT("shader type"));
		ReportUnresolved(Stats.UnresolvedVertexFactorySegments, TEXT("vertex factory"));
		ReportUnresolved(Stats.UnresolvedPipelineSegments, TEXT("shader pipeline"));
		if (!Stats.UnsupportedSegments.IsEmpty())
		{
			UE_LOGF(LogCookShadersCommandlet, Warning, "Entries of these shader kinds are not supported by this commandlet and are skipped: %ls",
				*FString::Join(Stats.UnsupportedSegments, TEXT(", ")));
		}
		return true;
	}

	// Finds the assets a debug group names. The cook ran its short-name table over the whole group, asset name
	// included (M_Foo_Landscape becomes M_Foo_Land), so a name matches both the assets called exactly that and the
	// assets whose shortened name is that. Both sets are returned: either could be the one the cook compiled.
	class FAssetNameResolver
	{
	public:
		explicit FAssetNameResolver(const TArray<FAssetData>& InAssetList)
			: AssetList(InAssetList)
		{
			for (int32 Index = 0; Index < AssetList.Num(); ++Index)
			{
				const FString AssetName = AssetList[Index].AssetName.ToString();
				ByName.Add(AssetName, Index);
				const FString ShortName = GetShortShaderDebugName(AssetName);
				if (ShortName != AssetName)
				{
					ByShortName.Add(ShortName, Index);
				}
			}
		}

		TArray<const FAssetData*> Resolve(const FString& Name) const
		{
			TArray<int32> Indices;
			ByName.MultiFind(Name, Indices);

			TArray<int32> ShortIndices;
			ByShortName.MultiFind(Name, ShortIndices);
			if (!ShortIndices.IsEmpty() && !ReportedShortNames.Contains(Name))
			{
				ReportedShortNames.Add(Name);
				UE_LOGF(LogCookShadersCommandlet, Display, "'%ls' matched asset '%ls' through the shader debug short-name table", *Name, *AssetList[ShortIndices[0]].AssetName.ToString());
			}
			Indices.Append(ShortIndices);

			TArray<const FAssetData*> Out;
			for (int32 Index : Indices)
			{
				Out.Add(&AssetList[Index]);
			}
			return Out;
		}

	private:
		const TArray<FAssetData>& AssetList;
		TMultiMap<FString, int32> ByName;
		TMultiMap<FString, int32> ByShortName;
		mutable TSet<FString> ReportedShortNames;
	};

	bool GetParentName(const FAssetData* InAssetData, FString& ParentName)
	{
		static const FName NAME_Parent = TEXT("Parent");
		FString ParentPathString = InAssetData->GetTagValueRef<FString>(NAME_Parent);

		int32 FirstCut = INDEX_NONE;
		ParentPathString.FindChar(L'\'', FirstCut);

		if (FirstCut != INDEX_NONE)
		{
			ParentName = ParentPathString.Mid(FirstCut + 1, ParentPathString.Len() - FirstCut - 2);
			return true;
		}

		return false;
	}

	// Compiles Niagara systems the way the cooker does: every object in the system's package gets
	// BeginCacheForCookedPlatformData, then the shader compiler is pumped until all of them report loaded.
	// Goes through UObject virtuals only, so no dependency on the Niagara modules.
	static void CookNiagaraSystems(const TArray<FString>& SystemPaths, const ITargetPlatform* TargetPlatform, double TimeoutSeconds)
	{
		TArray<UObject*> Objects;
		for (const FString& Path : SystemPaths)
		{
			UObject* System = LoadObject<UObject>(nullptr, *Path);
			if (!System)
			{
				UE_LOGF(LogCookShadersCommandlet, Warning, "Failed to load Niagara system '%ls'", *Path);
				continue;
			}
			ForEachObjectWithPackage(System->GetPackage(), [&Objects](UObject* Object)
			{
				Objects.Add(Object);
				return true;
			});
		}

		UE_LOGF(LogCookShadersCommandlet, Display, "Caching cooked data for %d object(s) in %d Niagara system package(s)...", Objects.Num(), SystemPaths.Num());
		for (UObject* Object : Objects)
		{
			Object->BeginCacheForCookedPlatformData(TargetPlatform);
		}

		// Niagara compiles through an asset compiling manager, so that has to be pumped alongside the shader compiler.
		// IsCachedCookedPlatformDataLoaded must not be called again once it has returned true, so finished objects drop out.
		TArray<UObject*> Pending = Objects;
		const double StartTime = FPlatformTime::Seconds();
		double LastReportTime = StartTime;
		while (!Pending.IsEmpty())
		{
			FAssetCompilingManager::Get().ProcessAsyncTasks(true);
			GShaderCompilingManager->ProcessAsyncResults(false, false);

			for (int32 Index = Pending.Num() - 1; Index >= 0; --Index)
			{
				if (Pending[Index]->IsCachedCookedPlatformDataLoaded(TargetPlatform))
				{
					Pending.RemoveAtSwap(Index);
				}
			}
			if (Pending.IsEmpty())
			{
				break;
			}

			const double Now = FPlatformTime::Seconds();
			if (Now - StartTime > TimeoutSeconds)
			{
				UE_LOGF(LogCookShadersCommandlet, Warning, "Gave up waiting for Niagara cooked data after %.0f seconds; %d object(s) still pending, first: %ls",
					TimeoutSeconds, Pending.Num(), *Pending[0]->GetPathName());
				break;
			}
			if (Now - LastReportTime > 30.0)
			{
				LastReportTime = Now;
				UE_LOGF(LogCookShadersCommandlet, Display, "Waiting on %d Niagara object(s), e.g. %ls", Pending.Num(), *Pending[0]->GetPathName());
			}
			FPlatformProcess::Sleep(0.01f);
		}

		// After a timeout the pending objects keep their cooked data: clearing it under an in-flight compile is not
		// safe, and waiting for the compiles to finish would make the timeout meaningless.
		if (Pending.IsEmpty())
		{
			GShaderCompilingManager->FinishAllCompilation();
		}
		for (UObject* Object : Objects)
		{
			if (!Pending.Contains(Object))
			{
				Object->ClearAllCachedCookedPlatformData();
			}
		}
	}

	// What the symbol export recorded for the formats cooked in this run, used to say why a requested entry is missing.
	struct FExportIndex
	{
		TMap<FString, FString> FileByDebugGroup;
		TSet<FString> FirstSegments;
		TMultiMap<FString, FString> HashesByMaterial;

		void Add(const FShaderSymbolExport& Export)
		{
			Export.ForEachExportedSymbol([this](const FString& SymbolFileName, const FString& DebugInfo)
			{
				if (DebugInfo.IsEmpty())
				{
					return;
				}
				FileByDebugGroup.Add(DebugInfo, SymbolFileName);

				int32 Slash = INDEX_NONE;
				const FString FirstSegment = DebugInfo.FindChar(TCHAR('/'), Slash) ? DebugInfo.Left(Slash) : DebugInfo;
				if (FirstSegments.Contains(FirstSegment))
				{
					return;
				}
				FirstSegments.Add(FirstSegment);

				FString Name, Hash;
				SplitMaterialSegment(FirstSegment, Name, Hash);
				if (!Hash.IsEmpty())
				{
					HashesByMaterial.Add(Name, Hash);
				}
			});
		}
	};

	static FString DescribeMissing(const FInfoRecord& Record, const FExportIndex& Index, const TSet<FString>& ResolvedMaterialNames, const TSet<FString>& ResolvedNiagaraNames)
	{
		if (const FString* LocalFile = Index.FileByDebugGroup.Find(Record.DebugGroup))
		{
			return FString::Printf(TEXT("compiled, but produced '%s' instead; the bytecode differs from the cook"), **LocalFile);
		}

		switch (Record.Type)
		{
		case ERecordType::Material:
		{
			if (Index.FirstSegments.Contains(Record.Name + TEXT("_") + Record.ShaderMapIdHash))
			{
				return TEXT("the shader map was compiled but did not include this shader");
			}
			TArray<FString> LocalHashes;
			Index.HashesByMaterial.MultiFind(Record.Name, LocalHashes);
			if (!LocalHashes.IsEmpty())
			{
				LocalHashes.Sort();
				const int32 MaxShown = 8;
				FString Shown = FString::Join(TArrayView<const FString>(LocalHashes.GetData(), FMath::Min(LocalHashes.Num(), MaxShown)), TEXT(", "));
				if (LocalHashes.Num() > MaxShown)
				{
					Shown += FString::Printf(TEXT(" and %d more"), LocalHashes.Num() - MaxShown);
				}
				return FString::Printf(TEXT("shader map id %s was not compiled; this run produced %s"), *Record.ShaderMapIdHash, *Shown);
			}
			if (!ResolvedMaterialNames.Contains(Record.Name))
			{
				return TEXT("no material asset with this name was found, with or without the shader debug short-name table applied");
			}
			return TEXT("no shader map was compiled for this material");
		}
		case ERecordType::Global:
			return TEXT("global shader not exported; the global shader map loaded from the DDC without symbols, or did not compile");
		case ERecordType::Niagara:
			return ResolvedNiagaraNames.Contains(Record.Name)
				? TEXT("the Niagara system was compiled but this shader was not exported")
				: TEXT("no Niagara system asset with this name was found");
		default:
			return FString::Printf(TEXT("'%s' shaders are not supported by this commandlet"), *Record.ShaderSegment);
		}
	}
};

using namespace CookShadersCommandlet;

UCookShadersCommandlet::UCookShadersCommandlet(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

int32 UCookShadersCommandlet::Main(const FString& Params)
{
	TArray<FString> Tokens;
	TArray<FString> Switches;
	TMap<FString, FString> ParamVals;
	UCommandlet::ParseCommandLine(*Params, Tokens, Switches, ParamVals);

	// Display help
	if (Switches.Contains("help"))
	{
		UE_LOGF(LogCookShadersCommandlet, Log, "CookShadersCommandlet");
		UE_LOGF(LogCookShadersCommandlet, Log, "Cook shaders based upon the options, ideal for generating symbols for shaders you need");
		UE_LOGF(LogCookShadersCommandlet, Log, "Options:");
		UE_LOGF(LogCookShadersCommandlet, Log, " Required: -targetPlatform=<platform>     (Target platform to cook shaders for, e.g. WindowsClient, etc. All formats for this platform will be cooked.)");
		UE_LOGF(LogCookShadersCommandlet, Log, " OR");
		UE_LOGF(LogCookShadersCommandlet, Log, " Required: -shaderFormat=<format>         (Cook only this shader format, e.g. PCD3D_SM6; resolves the platform automatically.)");
		UE_LOGF(LogCookShadersCommandlet, Log, " Optional: -ShaderSymbolsExport=<path>    (Set shader symbols output location.)");
		UE_LOGF(LogCookShadersCommandlet, Log, " Optional: -infoFile=<path>               (Path to ShaderSymbols.info file you want to find shaders from. Shortened names (r.DumpShaderDebugShortNames) are detected automatically.)");
		UE_LOGF(LogCookShadersCommandlet, Log, " Optional: -filter=<a,b,...>              (Recommended! Filter to shaders with any of these substrings in their hash or info data, requires -infoFile).");
		UE_LOGF(LogCookShadersCommandlet, Log, " Optional: -filterFile=<path>             (Additional filters, one per line; combined with -filter.)");
		UE_LOGF(LogCookShadersCommandlet, Log, " Optional: -material=<string>             (Cook this material if you don't have a .info file, can be Global for global shaders).");
		UE_LOGF(LogCookShadersCommandlet, Log, " Optional: -noglobals                     (Don't do global shaders, even if they match the filter.)");
		UE_LOGF(LogCookShadersCommandlet, Log, " Optional: -nomaterialinstances           (Don't do material instances)");
		UE_LOGF(LogCookShadersCommandlet, Log, " Optional: -noniagara                     (Don't cook Niagara systems, even if they match the filter.)");
		UE_LOGF(LogCookShadersCommandlet, Log, " Optional: -batchSize=<n>                 (Materials per compile request; keeps the per-request shader map buffer under its 2 GB limit. Default 256.)");
		UE_LOGF(LogCookShadersCommandlet, Log, " Optional: -niagaraTimeout=<seconds>      (Longest wait for a Niagara system's cooked data before moving on. Default 600.)");

		return 0;
	}

	// Setup
	TArray<FString> Filters;
	FString FilterArg;
	if (FParse::Value(*Params, TEXT("filter="), FilterArg, false))
	{
		FilterArg.ParseIntoArray(Filters, TEXT(","));
	}
	FString FilterFilePath;
	if (FParse::Value(*Params, TEXT("filterFile="), FilterFilePath, true))
	{
		TArray<FString> FilterLines;
		if (!FFileHelper::LoadFileToStringArray(FilterLines, *FilterFilePath))
		{
			UE_LOGF(LogCookShadersCommandlet, Error, "Unable to read filter file '%ls'", *FilterFilePath);
			return 1;
		}
		for (FString& FilterLine : FilterLines)
		{
			FilterLine.TrimStartAndEndInline();
			if (!FilterLine.IsEmpty())
			{
				Filters.Add(FilterLine);
			}
		}
	}
	FString MaterialString;
	FParse::Value(*Params, TEXT("material="), MaterialString, true);
	FString InfoFilePath;
	FParse::Value(*Params, TEXT("infoFile="), InfoFilePath, true);
	FString ShaderFormatString;
	FParse::Value(*Params, TEXT("shaderFormat="), ShaderFormatString, true);
	FName ShaderFormatFilter = ShaderFormatString.IsEmpty() ? NAME_None : FName(*ShaderFormatString);
	int32 BatchSize = 256;
	FParse::Value(*Params, TEXT("batchSize="), BatchSize);
	BatchSize = FMath::Max(1, BatchSize);
	const bool bNoGlobals = Switches.Contains(TEXT("noglobals"));
	const bool bNoMaterialInstances = Switches.Contains(TEXT("nomaterialinstances"));
	const bool bNoNiagara = Switches.Contains(TEXT("noniagara"));
	double NiagaraTimeoutSeconds = 600.0;
	FParse::Value(*Params, TEXT("niagaraTimeout="), NiagaraTimeoutSeconds);
	if (Switches.Contains(TEXT("useshortnames")))
	{
		UE_LOGF(LogCookShadersCommandlet, Display, "-useshortnames is no longer needed; shortened names in the info file are detected automatically.");
	}

	TArray<FInfoRecord> Info;

	// Check to see if we want Globals specifically
	TSet<FString> GlobalsToFind;
	if (!MaterialString.IsEmpty())
	{
		if (MaterialString == GlobalName)
		{
			// we don't have a way to specify global shader name, or compile one specifically
			GlobalsToFind.Add(GlobalName);
			MaterialString = TEXT("");
		}
	}

	// Load info file if requested
	if (!InfoFilePath.IsEmpty())
	{
		const FDebugNameResolver Resolver;
		FString InfoShaderFormat;
		if (!LoadAndParse(InfoFilePath, Filters, Resolver, Info, InfoShaderFormat))
		{
			UE_LOGF(LogCookShadersCommandlet, Error, "Unable to read / parse info file '%ls'", *InfoFilePath);
			return 1;
		}

		// The info file's symbols are all of one shader format, so its header is authoritative. Warn if a
		// conflicting -shaderFormat was supplied, then use the header's value.
		if (!InfoShaderFormat.IsEmpty())
		{
			const FName InfoShaderFormatName(*InfoShaderFormat);
			if (!ShaderFormatFilter.IsNone() && ShaderFormatFilter != InfoShaderFormatName)
			{
				UE_LOGF(LogCookShadersCommandlet, Warning,
					"Ignoring -shaderFormat=%ls; using '%ls' from the info file header instead.",
					*ShaderFormatFilter.ToString(), *InfoShaderFormat);
			}
			ShaderFormatFilter = InfoShaderFormatName;
		}
	}

	// Pre-process the info we have, separating out individual requests
	TArray<FODSCRequestPayload> IndividualRequests;
	TSet<FString> NiagaraSystemsToFind;
	for (const FInfoRecord& InfoRecord : Info)
	{
		switch (InfoRecord.Type)
		{
		case ERecordType::Global:
			GlobalsToFind.Add(InfoRecord.Name);
			break;

		case ERecordType::Niagara:
			NiagaraSystemsToFind.Add(InfoRecord.Name);
			break;

		case ERecordType::Material:
		{
			if (InfoRecord.ShaderTypeNames.IsEmpty() || !InfoRecord.bVertexFactoryResolved || !InfoRecord.bPipelineResolved)
			{
				// Still cooked through the whole-material pass below; only the targeted request is skipped.
				break;
			}

			FODSCRequestPayload* Match = IndividualRequests.FindByPredicate(
				[&InfoRecord](FODSCRequestPayload& Entry)
				{
					return (Entry.QualityLevel == InfoRecord.Quality) && (Entry.VertexFactoryName == InfoRecord.VertexFactory) && (Entry.MaterialName == InfoRecord.Name);
				}
			);

			if (Match)
			{
				for (const FString& ShaderTypeName : InfoRecord.ShaderTypeNames)
				{
					Match->ShaderTypeNames.AddUnique(ShaderTypeName);
				}
			}
			else
			{
				IndividualRequests.Add(FODSCRequestPayload(
					EShaderPlatform::SP_NumPlatforms, ERHIFeatureLevel::Num,
					InfoRecord.Quality, InfoRecord.Name, InfoRecord.VertexFactory, InfoRecord.Pipeline, InfoRecord.ShaderTypeNames, InfoRecord.Permutation, InfoRecord.FileName));
			}
			break;
		}

		default:
			break;
		}
	}

	// Load asset lists
	UE_LOGF(LogCookShadersCommandlet, Display, "Loading Asset Registry...");
	IAssetRegistry& AssetRegistry = FModuleManager::Get().LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	AssetRegistry.SearchAllAssets(true);

	TArray<FAssetData> MaterialList;
	TArray<FAssetData> MaterialInstanceList;
	TArray<FAssetData> NiagaraSystemList;
	if (!AssetRegistry.IsLoadingAssets())
	{
		if (!MaterialString.IsEmpty() || !IndividualRequests.IsEmpty() || !Info.IsEmpty())
		{
			AssetRegistry.GetAssetsByClass(UMaterial::StaticClass()->GetClassPathName(), MaterialList, true);
			AssetRegistry.GetAssetsByClass(UMaterialInstance::StaticClass()->GetClassPathName(), MaterialInstanceList, true);
		}
		if (!NiagaraSystemsToFind.IsEmpty())
		{
			AssetRegistry.GetAssetsByClass(FTopLevelAssetPath(TEXT("/Script/Niagara"), TEXT("NiagaraSystem")), NiagaraSystemList, true);
		}
	}

	// Locate full paths for the materials we have individual requests for & save materials to potentially find instances of.
	// A short material name from the info file can match multiple assets in the project (e.g. same-named materials in
	// different folders), so resolve the first match in place and duplicate the request for each additional match.
	const FAssetNameResolver MaterialResolver(MaterialList);
	TSet<FAssetData> MaterialsToFindInstancesOf;
	TSet<FString> ResolvedMaterialNames;
	TArray<FODSCRequestPayload> AdditionalRequests;
	for (auto& Req : IndividualRequests)
	{
		const FString RequestedMaterialName = Req.MaterialName;
		bool bResolved = false;
		for (const FAssetData* Entry : MaterialResolver.Resolve(RequestedMaterialName))
		{
			MaterialsToFindInstancesOf.Add(*Entry);
			ResolvedMaterialNames.Add(RequestedMaterialName);
			if (!bResolved)
			{
				Req.MaterialName = Entry->GetObjectPathString();
				bResolved = true;
			}
			else
			{
				FODSCRequestPayload& AdditionalReq = AdditionalRequests.Add_GetRef(Req);
				AdditionalReq.MaterialName = Entry->GetObjectPathString();
			}
		}
	}
	IndividualRequests.Append(AdditionalRequests);

	// Materials named in the info file whose shaders could not be requested individually still get cooked whole.
	for (const FInfoRecord& InfoRecord : Info)
	{
		if (InfoRecord.Type == ERecordType::Material && !ResolvedMaterialNames.Contains(InfoRecord.Name))
		{
			for (const FAssetData* Entry : MaterialResolver.Resolve(InfoRecord.Name))
			{
				MaterialsToFindInstancesOf.Add(*Entry);
				ResolvedMaterialNames.Add(InfoRecord.Name);
			}
		}
	}

	// Also locate and add materials matched from the command line switch
	TArray<FString> MaterialsRequested;
	if (!MaterialString.IsEmpty())
	{
		for (const FAssetData& It : MaterialList)
		{
			FString AssetString = It.AssetName.ToString();
			if (AssetString.Contains(MaterialString))
			{
				MaterialsRequested.Add(*It.GetObjectPathString());
				MaterialsToFindInstancesOf.Add(It);
			}
		}
	}

	// Iterate instances and find ones which depend upon the materials we are interested in
	if (!bNoMaterialInstances && MaterialsToFindInstancesOf.Num())
	{
		// for faster name lookups
		TMap<FString, int32> MaterialInstanceNameToIndex;
		int32 Index = 0;
		for (const FAssetData& Instance : MaterialInstanceList)
		{
			MaterialInstanceNameToIndex.Emplace(Instance.GetSoftObjectPath().ToString(), Index++);
		}

		TSet<FString> MaterialsToFindInstancesOfNames;
		for (const FAssetData& Instance : MaterialsToFindInstancesOf)
		{
			MaterialsToFindInstancesOfNames.Emplace(Instance.GetSoftObjectPath().ToString());
		}

		TArray<FODSCRequestPayload> InstancedRequests;
		for (const FAssetData& InstanceIt : MaterialInstanceList)
		{
			FString ParentName;
			const FAssetData* Cur = &InstanceIt;
			const FAssetData* Parent = Cur;
			while (Parent && GetParentName(Cur, ParentName))
			{
				if (MaterialsToFindInstancesOfNames.Find(ParentName))
				{
					FString InstanceName = *InstanceIt.GetSoftObjectPath().ToString();
					bool bRequestedIndividually = false;
					// duplicate any relevant material requests using the instance name instead of material name
					for (auto& ReqIt : IndividualRequests)
					{
						if (ReqIt.MaterialName == ParentName)
						{
							FODSCRequestPayload Req(ReqIt);
							Req.MaterialName = InstanceName;
							InstancedRequests.Add(Req);
							bRequestedIndividually = true;
						}
					}
					if (!bRequestedIndividually)
					{
						// No targeted request covers this instance, so cook it whole.
						MaterialsRequested.Add(InstanceName);
					}
					break;
				}

				// if our Parent is also an instance, iterate back up the hierarchy, otherwise stop iterating
				int32* IndexPtr = MaterialInstanceNameToIndex.Find(ParentName);
				Parent = IndexPtr ? &MaterialInstanceList[*IndexPtr] : nullptr;
				Cur = Parent;
			}
		}
		IndividualRequests.Append(InstancedRequests);
	}

	// Add all the unique materials found into the materials requested list
	// This is to make sure if individual requests fail to compile the shaders we want, we catch them
	// This helps catch unusual shader types which don't match their debug info
	TSet<FString> UniqueRequestedMaterials(MaterialsRequested);
	for (const FODSCRequestPayload& Req : IndividualRequests)
	{
		UniqueRequestedMaterials.Add(Req.MaterialName);
	}
	for (const FAssetData& Entry : MaterialsToFindInstancesOf)
	{
		UniqueRequestedMaterials.Add(Entry.GetObjectPathString());
	}
	MaterialsRequested = UniqueRequestedMaterials.Array();

	// Resolve Niagara systems by asset name; the system name in the debug group went through the same short-name table.
	TArray<FString> NiagaraSystemsRequested;
	TSet<FString> ResolvedNiagaraNames;
	const FAssetNameResolver NiagaraResolver(NiagaraSystemList);
	for (const FString& SystemName : NiagaraSystemsToFind)
	{
		for (const FAssetData* Entry : NiagaraResolver.Resolve(SystemName))
		{
			NiagaraSystemsRequested.AddUnique(Entry->GetObjectPathString());
			ResolvedNiagaraNames.Add(SystemName);
		}
	}
	for (const FString& SystemName : NiagaraSystemsToFind)
	{
		if (!ResolvedNiagaraNames.Contains(SystemName))
		{
			UE_LOGF(LogCookShadersCommandlet, Warning, "Niagara system '%ls' was not found in the asset registry", *SystemName);
		}
	}
	if (bNoNiagara)
	{
		NiagaraSystemsRequested.Empty();
	}

	// Did we find anything to do?
	if (MaterialsRequested.IsEmpty() && GlobalsToFind.IsEmpty() && IndividualRequests.IsEmpty() && NiagaraSystemsRequested.IsEmpty())
	{
		UE_LOGF(LogCookShadersCommandlet, Display, "Couldn't find anything to process!");
		return 0;
	}

	// Requested symbol files confirmed exported, accumulated across formats.
	TSet<FString> FoundSymbols;
	FExportIndex ExportIndex;

	// With -shaderformat we search all target platforms for the one providing that format; otherwise we
	// cook for the active platforms selected via -targetPlatform.
	ITargetPlatformManagerModule* TPM = GetTargetPlatformManager();
	const TArray<ITargetPlatform*>& Platforms = ShaderFormatFilter.IsNone()
		? TPM->GetActiveTargetPlatforms()
		: TPM->GetTargetPlatforms();

	bool bResolvedShaderFormat = false;
	for (int32 Index = 0; Index < Platforms.Num() && !bResolvedShaderFormat; Index++)
	{
		TArray<FName> DesiredShaderFormats;
		Platforms[Index]->GetAllTargetedShaderFormats(DesiredShaderFormats);
		bool bNiagaraCookedForPlatform = false;

		for (int32 FormatIndex = 0; FormatIndex < DesiredShaderFormats.Num(); FormatIndex++)
		{
			if (!ShaderFormatFilter.IsNone() && DesiredShaderFormats[FormatIndex] != ShaderFormatFilter)
			{
				continue;
			}

			const auto* Platform = Platforms[Index];
			const EShaderPlatform ShaderPlatform = ShaderFormatToLegacyShaderPlatform(DesiredShaderFormats[FormatIndex]);
			FString ShaderPlatformName = LexToString(ShaderPlatform);
			FString PlatformName = Platform->PlatformName();
			ERHIFeatureLevel::Type FeatureLevel = GetMaxSupportedFeatureLevel(ShaderPlatform);

			UE_LOGF(LogCookShadersCommandlet, Log, "Working on %ls %ls", *PlatformName, *ShaderPlatformName);

			// Setup. RecompileShadersForRemote serializes every compiled shader map into OutMeshMaterialMaps, which is
			// capped at 2 GB, so requests go out in batches and the buffer is reset between them.
			TArray<uint8> OutGlobalShaderMap;
			TArray<uint8> OutMeshMaterialMaps;
			TArray<FString> OutModifiedFiles;
			FString OutputDir;
			FShaderRecompileData Arguments(PlatformName, ShaderPlatform, ODSCRecompileCommand::None, &OutModifiedFiles, &OutMeshMaterialMaps, &OutGlobalShaderMap);

			// Cook individual requests
			if (!IndividualRequests.IsEmpty())
			{
				UE_LOGF(LogCookShadersCommandlet, Display, "Cooking %d individual shader request(s)...", IndividualRequests.Num());

				// Adjust our requests for the current Platform and Feature Level and run them
				for (auto& I : IndividualRequests)
				{
					I.ShaderPlatform = ShaderPlatform;
					I.FeatureLevel = FeatureLevel;
				}
				for (int32 Start = 0; Start < IndividualRequests.Num(); Start += BatchSize)
				{
					const int32 Count = FMath::Min(BatchSize, IndividualRequests.Num() - Start);
					Arguments.ShadersToRecompile = TArray<FODSCRequestPayload>(IndividualRequests.GetData() + Start, Count);
					OutMeshMaterialMaps.Reset();
					RecompileShadersForRemote(Arguments, OutputDir);
				}
				Arguments.ShadersToRecompile.Empty();
			}

			// Cook global shaders unless disabled
			if (!bNoGlobals && !GlobalsToFind.IsEmpty())
			{
				// GlobalsToFind has the list of global shaders we are interested in, although we can only compile all globals today
				UE_LOGF(LogCookShadersCommandlet, Display, "Cooking Global Shaders...");
				Arguments.CommandType = ODSCRecompileCommand::Global;
				OutMeshMaterialMaps.Reset();
				RecompileShadersForRemote(Arguments, OutputDir);
				OutGlobalShaderMap.Reset();
			}

			// Cook materials
			if (!MaterialsRequested.IsEmpty())
			{
				UE_LOGF(LogCookShadersCommandlet, Display, "Cooking %d material(s)...", MaterialsRequested.Num());
				Arguments.CommandType = ODSCRecompileCommand::Material;
				for (int32 Start = 0; Start < MaterialsRequested.Num(); Start += BatchSize)
				{
					const int32 Count = FMath::Min(BatchSize, MaterialsRequested.Num() - Start);
					Arguments.MaterialsToLoad = TArray<FString>(MaterialsRequested.GetData() + Start, Count);
					OutMeshMaterialMaps.Reset();
					RecompileShadersForRemote(Arguments, OutputDir);
				}
				Arguments.MaterialsToLoad.Empty();
			}

			// Cook Niagara systems. One pass covers every format of the platform, so do it for the first format only.
			if (!NiagaraSystemsRequested.IsEmpty() && !bNiagaraCookedForPlatform)
			{
				UE_LOGF(LogCookShadersCommandlet, Display, "Cooking %d Niagara system(s)...", NiagaraSystemsRequested.Num());
				CookNiagaraSystems(NiagaraSystemsRequested, Platform, NiagaraTimeoutSeconds);
				bNiagaraCookedForPlatform = true;
			}

			if (!Info.IsEmpty())
			{
				const FShaderSymbolExport& Export = FShaderSymbolExport::GetOrCreate(DesiredShaderFormats[FormatIndex]);
				for (const FInfoRecord& InfoRecord : Info)
				{
					if (Export.WasSymbolFileExported(InfoRecord.FileName))
					{
						FoundSymbols.Add(InfoRecord.FileName);
					}
				}
				ExportIndex.Add(Export);
			}

			if (!ShaderFormatFilter.IsNone())
			{
				// Niagara cooks every format of the platform, and all formats export into the same -ShaderSymbolsExport
				// folder, so finalize the others first and let the requested format write the manifest last.
				for (const FName& OtherFormat : DesiredShaderFormats)
				{
					if (OtherFormat != DesiredShaderFormats[FormatIndex])
					{
						FShaderSymbolExport::Shutdown(OtherFormat);
					}
				}
			}
			FShaderSymbolExport::Shutdown(DesiredShaderFormats[FormatIndex]);

			if (!ShaderFormatFilter.IsNone())
			{
				// Symbols are keyed by format, so cooking it on one matching platform is sufficient.
				bResolvedShaderFormat = true;
				break;
			}
		}
	}

	if (!ShaderFormatFilter.IsNone() && !bResolvedShaderFormat)
	{
		UE_LOGF(LogCookShadersCommandlet, Error, "No target platform provides shader format '%ls'.", *ShaderFormatFilter.ToString());
		return 1;
	}

	// Validate the manifest entries we were asked for against the symbol files FShaderSymbolExport
	// reported, counting how many of the requested files were generated and saying why the rest are missing.
	if (!Info.IsEmpty())
	{
		int32 FoundCount = 0;
		for (const FInfoRecord& InfoRecord : Info)
		{
			if (FoundSymbols.Contains(InfoRecord.FileName))
			{
				++FoundCount;
			}
			else
			{
				UE_LOGF(LogCookShadersCommandlet, Warning, "Did not generate symbol file '%ls' for '%ls': %ls",
					*InfoRecord.FileName, *InfoRecord.DebugGroup, *DescribeMissing(InfoRecord, ExportIndex, ResolvedMaterialNames, ResolvedNiagaraNames));
			}
		}

		UE_LOGF(LogCookShadersCommandlet, Display, "Generated %d of %d requested symbol file(s).", FoundCount, Info.Num());

		// Fail the run if the filter matched manifest entries but no matching files were generated.
		if (FoundCount == 0)
		{
			UE_LOGF(LogCookShadersCommandlet, Error, "No symbol files were generated for the requested filters.");
			return 1;
		}
	}

	UE_LOGF(LogCookShadersCommandlet, Display, "Done CookShadersCommandlet");
	return 0;
}
