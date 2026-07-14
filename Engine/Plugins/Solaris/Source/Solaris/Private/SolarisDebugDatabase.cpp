// Copyright Epic Games, Inc. All Rights Reserved.

// Must include its own header first
#include "SolarisDebugDatabase.h"
#include "VerseDebugData.h"
#include "ISolarisModule.h"
#include "SolarisDebugSnapshot.h"
#include "SolarisDebugPackageMapping.h"
#include "SolarisRuntime.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "UObject/Class.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "VerseStats.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMPackageName.h"

#if WITH_VERSE_BPVM
#include "VerseTask.h"
#endif // WITH_VERSE_BPVM

DECLARE_CYCLE_STAT(TEXT("Verse Diagnostic Callstack Generation Time"), STAT_VerseDiagnosticCallstackGenerationTime, STATGROUP_Verse);

static int32 bVerseGetDebugCallstackShouldDumpTimeTaken = 0;
static FAutoConsoleVariableRef CVarVerseGetDebugCallstackShouldDumpTimeTaken(TEXT("Verse.Diagnostics.GetDebugCallstackShouldDumpTimeTaken"), bVerseGetDebugCallstackShouldDumpTimeTaken, TEXT("If true, log the time GetDebugCallstack takes"));

DEFINE_LOG_CATEGORY_STATIC(LogSolarisDebugDatabase, Log, All);

/* FSolarisPackageDebugData
 *****************************************************************************/

FSolarisPackageDebugData::FFunctionDebugInfo::FFunctionDebugInfo(UFunction* InFunction /*= nullptr*/)
	: FunctionPathName(InFunction ? InFunction->GetPathName() : FString())
	, Function(InFunction)
{
}

FArchive& operator<<(FArchive& Ar, FSolarisPackageDebugData& DebugData)
{
	Ar << DebugData.Snippets;
	Ar << DebugData.Functions;

	if (Ar.IsLoading())
	{
		// Regenerate function lookup index
		DebugData.FunctionLookup.Reset();
		DebugData.FunctionLookup.Reserve(DebugData.Functions.Num());
		for (int32 FunctionIndex = 0; FunctionIndex < DebugData.Functions.Num(); ++FunctionIndex)
		{
			DebugData.FunctionLookup.Add(DebugData.Functions[FunctionIndex].FunctionPathName, FunctionIndex);
		}

		// Regenerate snippet lookup index
		DebugData.SnippetLookup.Reset();
		DebugData.SnippetLookup.Reserve(DebugData.Snippets.Num());
		for (int32 SnippetIndex = 0; SnippetIndex < DebugData.Snippets.Num(); ++SnippetIndex)
		{
			const uLang::CUTF8String& Path = DebugData.Snippets[SnippetIndex].Path;
			if (ensure(Path.ByteLen()))
			{
				DebugData.SnippetLookup.Add(Path, SnippetIndex);
			}
		}
	}

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FSolarisPackageDebugData::FFunctionTracepoint& Tracepoint)
{
	Ar << Tracepoint.ByteCodeOffset;
	Ar << Tracepoint.SnippetIndex;
	Ar << Tracepoint.Locus._Row;
	Ar << Tracepoint.Locus._Column;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FSolarisPackageDebugData::FFunctionDebugInfo& DebugInfo)
{
	Ar << DebugInfo.FunctionPathName;
	Ar << DebugInfo.Tracepoints;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FSolarisPackageDebugData::FSnippet& Snippet)
{
	int32 Length = Snippet.Path.ByteLen();
	Ar << Length;
	if (Ar.IsLoading())
	{
		Snippet.Path = uLang::CUTF8String(Length, [&Ar, Length](uLang::UTF8Char* Memory) { Ar.Serialize(Memory, Length); });
	}
	else
	{
		Ar.Serialize((void*)Snippet.Path.AsUTF8(), Length);
	}
	return Ar;
}

int32 FSolarisPackageDebugData::FindOrAddSnippet(const uLang::CUTF8StringView& SnippetPath)
{
	int32& SnippetIndex = SnippetLookup.FindOrAdd(SnippetPath, INDEX_NONE);
	if (SnippetIndex == INDEX_NONE)
	{
		SnippetIndex = Snippets.Num();
		Snippets.Add({ SnippetPath });
	}
	return SnippetIndex;
}

int32 FSolarisPackageDebugData::AddFunction(UFunction* Function)
{
	int32 NewFunctionIndex = Functions.Num();
	Functions.Emplace(Function);
	FunctionLookup.Add(Functions[NewFunctionIndex].FunctionPathName, NewFunctionIndex);
	return NewFunctionIndex;
}

int32 FSolarisPackageDebugData::AddTracepoint(int32 SnippetIndex, const uLang::STextPosition& Locus, int32 FunctionIndex, CodeSkipSizeType ByteCodeOffset)
{
    FSolarisPackageDebugData::FFunctionDebugInfo& FunctionInfo = Functions[FunctionIndex];

    {
        const uint8* Code = &FunctionInfo.Function->Script[ByteCodeOffset];
        (void)ensure(*Code == EX_Tracepoint || *Code == EX_Breakpoint);
    }

	TArray<FFunctionTracepoint>& TracepointsArray = FunctionInfo.Tracepoints;
	int32 NewTracepointIndex = TracepointsArray.Num();
	TracepointsArray.Add({ ByteCodeOffset, SnippetIndex, Locus });
	return NewTracepointIndex;
}

/* FSolarisDebugDatabase
 *****************************************************************************/

FSolarisDebugDatabase::FSolarisDebugDatabase(FSolarisDebugDataFactory&& InDebugDataFactory) 
    : PostGCHandle(FCoreUObjectDelegates::GetPostGarbageCollect().AddRaw(this, &FSolarisDebugDatabase::OnPostGarbageCollect))
    , DebugDataFactory(MoveTemp(InDebugDataFactory)) 
{
}

FSolarisDebugDatabase::~FSolarisDebugDatabase()
{
    FCoreUObjectDelegates::GetPostGarbageCollect().Remove(PostGCHandle);
}

void FSolarisDebugDatabase::OnPostGarbageCollect()
{
    for (typename FunctionCacheType::TIterator MapIt(FunctionCache); MapIt; ++MapIt)
    {
        if (!MapIt.Key().ResolveObjectPtr())
        {
            MapIt.RemoveCurrent();
        }
    }
}

TOptional<FSolarisDebugDatabase::FTracepoint> FSolarisDebugDatabase::GetTracepoint(ETracepointId Id) const
{
	if (Id == ETracepointId::Unspecified)
	{
		return TOptional<FTracepoint>();
	}

	int32 PackageIndex = GetPackageIndexFromId(Id);
	UVerseDebugData* Package = Packages[PackageIndex];
	if (!Package || !Package->IsValidLowLevel())
	{
		return TOptional<FTracepoint>();
	}

	FSolarisPackageDebugData::FFunctionDebugInfo& FunctionInfo = Package->DebugData->Functions[GetFunctionIndexFromId(Id)];
	if (!FunctionInfo.Function.IsValid())
	{
		FunctionInfo.Function = FindObject<UFunction>(nullptr, *FunctionInfo.FunctionPathName, EFindObjectFlags::ExactClass);
		if (!FunctionInfo.Function.IsValid())
		{
			return TOptional<FTracepoint>();
		}
	}

	const FSolarisPackageDebugData::FFunctionTracepoint& Tracepoint = FunctionInfo.Tracepoints[GetTracepointIndexFromId(Id)];
	uint8* Code = &FunctionInfo.Function->Script[Tracepoint.ByteCodeOffset];
    if (ensure(*Code == EX_Tracepoint || *Code == EX_Breakpoint))
    {
        return TOptional<FTracepoint>({ MakeSnippetId(MakePackageId(PackageIndex), Tracepoint.SnippetIndex), Tracepoint.Locus, Code });
    }
    return TOptional<FTracepoint>();
}

const uLang::CUTF8String& FSolarisDebugDatabase::GetSnippetPath(ESnippetId Id) const
{
	UVerseDebugData* Package = Packages[GetPackageIndexFromId(Id)];
	if (!ensure(Package))
	{
		return uLang::CUTF8String::GetEmpty();
	}

	return Package->DebugData->Snippets[GetSnippetIndexFromId(Id)].Path;
}

FSolarisDebugDatabase::ETracepointId FSolarisDebugDatabase::FindFirstTracepointAfterSourceCodeLocus(ESnippetId SnippetId, const uLang::STextPosition& Locus) const
{
	int32 PackageIndex = GetPackageIndexFromId(SnippetId);
	UVerseDebugData* Package = Packages[PackageIndex];
	if (!Package || !ensure(Package->DebugData.IsValid()))
	{
		return ETracepointId::Unspecified;
	}

	int32 MinRowDiff = MAX_int32;
	int32 MinColumnDiff = MAX_int32;
	int32 LocusColumn = Locus._Column != uLang::uint32_invalid ? int32(Locus._Column) : 0;
	ETracepointId ClosestMatch = ETracepointId::Unspecified;

	FSolarisPackageDebugData& PackageDebugData = *Package->DebugData;
	for (int32 FunctionIndex = 0; FunctionIndex < PackageDebugData.Functions.Num(); ++FunctionIndex)
	{
		const FSolarisPackageDebugData::FFunctionDebugInfo& FunctionInfo = PackageDebugData.Functions[FunctionIndex];
		for (int32 TracepointIndex = 0; TracepointIndex < FunctionInfo.Tracepoints.Num(); ++TracepointIndex)
		{
			const FSolarisPackageDebugData::FFunctionTracepoint& Tracepoint = FunctionInfo.Tracepoints[TracepointIndex];
			if (Tracepoint.SnippetIndex == GetSnippetIndexFromId(SnippetId))
			{
				int32 RowDiff = int32(Tracepoint.Locus._Row) - int32(Locus._Row);
				if (RowDiff >= 0)
				{
					if (RowDiff < MinRowDiff)
					{
						MinRowDiff = RowDiff;
						ClosestMatch = MakeTracepointId(MakeFunctionId(MakePackageId(PackageIndex), FunctionIndex), TracepointIndex);
					}
					if (RowDiff == 0)
					{
						int32 ColumnDiff = int32(Tracepoint.Locus._Column) - LocusColumn;
						if (ColumnDiff >= 0 && ColumnDiff < MinColumnDiff)
						{
							MinColumnDiff = ColumnDiff;
							ClosestMatch = MakeTracepointId(MakeFunctionId(MakePackageId(PackageIndex), FunctionIndex), TracepointIndex);
						}
					}
				}
			}
		}
	}

	return ClosestMatch;
}

FSolarisDebugDatabase::ETracepointId FSolarisDebugDatabase::FindLastTracepointBeforeByteCodeOffset(EFunctionId FunctionId, CodeSkipSizeType ByteCodeOffset) const
{
	if (FunctionId == EFunctionId::Unspecified)
	{
		return ETracepointId::Unspecified;
	}

	UVerseDebugData* Package = Packages[GetPackageIndexFromId(FunctionId)];
	if (!Package || !ensure(Package->DebugData.IsValid()))
	{
		return ETracepointId::Unspecified;
	}

	const FSolarisPackageDebugData::FFunctionDebugInfo& FunctionInfo = Package->DebugData->Functions[GetFunctionIndexFromId(FunctionId)];
	const TArray<FSolarisPackageDebugData::FFunctionTracepoint>& TracepointsArray = FunctionInfo.Tracepoints;

	int32 MinDiff = MAX_int32;
	ETracepointId ClosestMatch = ETracepointId::Unspecified;
	for (int32 TracepointIndex = 0; TracepointIndex < TracepointsArray.Num(); ++TracepointIndex)
	{
		const FSolarisPackageDebugData::FFunctionTracepoint& Tracepoint = TracepointsArray[TracepointIndex];
		int32 Diff = int32(ByteCodeOffset) - int32(Tracepoint.ByteCodeOffset);
		if (Diff >= 0 && Diff < MinDiff)
		{
			MinDiff = Diff;
			ClosestMatch = MakeTracepointId(FunctionId, TracepointIndex);
		}
	}

	return ClosestMatch;
}

FSolarisDebugDatabase::ESnippetId FSolarisDebugDatabase::FindSnippet(const FSolarisDebugSnippetPath& SnippetPath) const
{
	const int32* PackageIndex = PackageLookup.Find(SnippetPath.VersePackageName);
	if (!PackageIndex)
	{
		return ESnippetId::Unspecified;
	}

	UVerseDebugData* Package = Packages[*PackageIndex];
	if (!Package || !ensure(Package->DebugData.IsValid()))
	{
		return ESnippetId::Unspecified;
	}

	const TArray<FSolarisPackageDebugData::FSnippet>& Snippets = Package->DebugData->Snippets;
	for (int32 SnippetIndex = 0; SnippetIndex < Snippets.Num(); ++SnippetIndex)
	{
		if (Snippets[SnippetIndex].Path == SnippetPath.PackageRelativePath)
		{
			return MakeSnippetId(MakePackageId(*PackageIndex), SnippetIndex);
		}
	}

	return ESnippetId::Unspecified;
}

FSolarisDebugDatabase::ESnippetId FSolarisDebugDatabase::FuzzyFindSnippet(const uLang::CUTF8StringView& FullSnippetPath, FSolarisDebugSnippetPath* OutSnippetPath) const
{
	uLang::CUTF8String NormalizedSnippetPath = uLang::FilePathUtils::NormalizePath(FullSnippetPath);
	for (int32 PackageIndex = 0; PackageIndex < Packages.Num(); ++PackageIndex)
	{
		UVerseDebugData* Package = Packages[PackageIndex];
		if (Package && Package->DebugData.IsValid())
		{	
			const TArray<FSolarisPackageDebugData::FSnippet>& Snippets = Package->DebugData->Snippets;
			for (int32 SnippetIndex = 0; SnippetIndex < Snippets.Num(); ++SnippetIndex)
			{
				const uLang::CUTF8String& PackageRelativePath = Snippets[SnippetIndex].Path;
				uLang::CUTF8StringView SnippetSubPath = NormalizedSnippetPath.ToStringView().SubViewEnd(PackageRelativePath.ByteLen());
				if (PackageRelativePath == SnippetSubPath)
				{
					if (OutSnippetPath)
					{					
						const FName* VersePackageName = PackageLookup.FindKey(PackageIndex);
						if (ensure(VersePackageName))
						{
							OutSnippetPath->VersePackageName = *VersePackageName;
						}
						OutSnippetPath->PackageRelativePath = PackageRelativePath;
					}
					return MakeSnippetId(MakePackageId(PackageIndex), SnippetIndex);
				}
			}
		}
	}

	return ESnippetId::Unspecified;
}

FSolarisDebugDatabase::ESnippetId FSolarisDebugDatabase::FindOrAddSnippet(EPackageId PackageId, const uLang::CUTF8StringView& SnippetPath)
{
	UVerseDebugData* Package = Packages[GetPackageIndexFromId(PackageId)];
	if (!ensure(Package && Package->DebugData))
	{
		return ESnippetId::Unspecified;
	}

	return MakeSnippetId(PackageId, Package->DebugData->FindOrAddSnippet(SnippetPath));
}

FSolarisDebugDatabase::FFoundFunction FSolarisDebugDatabase::FindFunction(UFunction* Function) const
{
	if (!Function)
	{
		return { };
	}

    auto MakeCacheEntry = [this, Function]() -> FFoundFunction
    {
        FName VersePackageName = Verse::FPackageName::GetVersePackageNameFromUPackagePath(Function->GetOutermost()->GetFName());
        const int32* PackageIndex = PackageLookup.Find(VersePackageName);
        if (!PackageIndex)
        {
            return { };
        }

        UVerseDebugData* Package = Packages[*PackageIndex];
        if (!Package || !ensure(Package->DebugData.IsValid()))
        {
            return { };
        }

        const int32* FunctionIndex = Package->DebugData->FunctionLookup.Find(Function->GetPathName());
        if (!FunctionIndex)
        {
            return { };
        }

        // Cache the function pointer
        Package->DebugData->Functions[*FunctionIndex].Function = Function;

        EFunctionId FunctionId = MakeFunctionId(MakePackageId(*PackageIndex), *FunctionIndex);
        uLang::CUTF8String FunctionName;
#if WITH_VERSE_BPVM // Temp hack pending a proper refactor of this system for the new VM
		if (Function->GetOwnerClass()->IsChildOf(verse::task::StaticClass()))
        {
            FunctionName = DemangleTaskName(Function->GetOwnerClass()->GetName());
        }
        else
#endif
        {
            FunctionName = DemangleFunctionName(Function->GetName());
        }

        return FFoundFunction { FunctionId, FunctionName };
    };

    FObjectKey FunctionKey { Function };
    if (auto* Result = FunctionCache.Find(FunctionKey))
    {
#if DO_GUARD_SLOW
        ULANG_ASSERT(*Result == MakeCacheEntry());
#endif
        return *Result;
    }

    FFoundFunction Result = MakeCacheEntry();
    FunctionCache.Add(FunctionKey, Result);
    return Result;
}

FSolarisDebugDatabase::EFunctionId FSolarisDebugDatabase::FindOrAddFunction(EPackageId PackageId, UFunction* Function)
{
	if (PackageId == EPackageId::Unspecified)
	{
		return EFunctionId::Unspecified;
	}

	UVerseDebugData* Package = Packages[GetPackageIndexFromId(PackageId)];
	if (!Package || !ensure(Package->DebugData.IsValid()))
	{
		return EFunctionId::Unspecified;
	}

	const int32* FunctionIndex = Package->DebugData->FunctionLookup.Find(Function->GetPathName());
	if (FunctionIndex)
	{
		return MakeFunctionId(PackageId, *FunctionIndex);
	}

	int32 NewFunctionIndex = Package->DebugData->AddFunction(Function);
	if (!ensure(NewFunctionIndex < (1 << IdFunctionBits)))
	{
		return EFunctionId::Unspecified;
	}

	return MakeFunctionId(PackageId, NewFunctionIndex);
}

FSolarisDebugDatabase::EPackageId FSolarisDebugDatabase::FindOrAddPackage(FName VersePackageName)
{
	int32 NewPackageIndex = GetNewPackageIndex();
	if (!ensure(NewPackageIndex < (1 << IdPackageBits))) // Increase IdPackageBits if this fires
	{
		return EPackageId::Unspecified;
	}
	int32& LookedupPackageIndex = PackageLookup.FindOrAdd(VersePackageName, NewPackageIndex);
	if (LookedupPackageIndex == NewPackageIndex)
	{
		UVerseDebugData* DebugData = DebugDataFactory(VersePackageName);
		if (LookedupPackageIndex == Packages.Num())
		{
			Packages.Add(DebugData);
		}
		else
		{
			Packages[LookedupPackageIndex] = DebugData;
		}
	}
	return MakePackageId(LookedupPackageIndex);
}

FSolarisDebugDatabase::EPackageId FSolarisDebugDatabase::SetOrAddPackage(FName VersePackageName, UVerseDebugData* DebugData)
{
	if (DebugData)
	{
		int32 NewPackageIndex = GetNewPackageIndex();
		if (!ensure(NewPackageIndex < (1 << IdPackageBits))) // Increase IdPackageBits if this fires
		{
			return EPackageId::Unspecified;
		}

		int32& LookedupPackageIndex = PackageLookup.FindOrAdd(VersePackageName, NewPackageIndex);
		if (LookedupPackageIndex == Packages.Num())
		{
			Packages.Add(DebugData);
		}
		else
		{
			Packages[LookedupPackageIndex] = DebugData;
		}

		return MakePackageId(LookedupPackageIndex);
	}

	const int32* LookedupPackageIndex = PackageLookup.Find(VersePackageName);
	if (LookedupPackageIndex)
	{
		Packages[*LookedupPackageIndex] = nullptr;
		PackageLookup.Remove(VersePackageName);
	}

	return EPackageId::Unspecified;
}

UObject* FSolarisDebugDatabase::GetDebugDataForPackage(FName VersePackageName) const
{
	const int32* LookedupPackageIndex = PackageLookup.Find(VersePackageName);
	if (LookedupPackageIndex)
	{
		return Packages[*LookedupPackageIndex];
	}
	return nullptr;
}

void FSolarisDebugDatabase::ReleasePackage(FName VersePackageName)
{
	SetOrAddPackage(VersePackageName, nullptr);
}

FSolarisDebugDatabase::ETracepointId FSolarisDebugDatabase::AddTracepoint(ESnippetId SnippetId, const uLang::STextPosition& Locus, EFunctionId FunctionId, CodeSkipSizeType ByteCodeOffset)
{
	if (FunctionId == EFunctionId::Unspecified)
	{
		return ETracepointId::Unspecified;
	}

	UVerseDebugData* Package = Packages[GetPackageIndexFromId(FunctionId)];
	if (!Package || !ensure(Package->DebugData.IsValid()))
	{
		return ETracepointId::Unspecified;
	}

	int32 TracepointIndex = Package->DebugData->AddTracepoint(GetSnippetIndexFromId(SnippetId), Locus, GetFunctionIndexFromId(FunctionId), ByteCodeOffset);
	if (!ensure(TracepointIndex < (1 << IdTracepointBits)))
	{
		return ETracepointId::Unspecified;
	}
	return MakeTracepointId(FunctionId, TracepointIndex);
}

bool FSolarisDebugDatabase::GetDebugCallstack(const FFrame* Frame, FSolarisMapPathToClient&& MapPathToClient, Verse::EDebugCallstackOptions Options, FSolarisAddDiagnosticEntry&& AddDiagnosticEntry)
{
#if DO_BLUEPRINT_GUARD
	SCOPE_CYCLE_COUNTER(STAT_VerseDiagnosticCallstackGenerationTime);

	FSolarisDebugSnapshot Snapshot(Frame->Object, *Frame, 0);

	double StartTime = 0;
	if (bVerseGetDebugCallstackShouldDumpTimeTaken)
	{
		StartTime = FPlatformTime::Seconds();
	}

	int Depth = 0;
	for (const FSolarisStackFrame& SolarisFrame : Snapshot.StackFrames)
	{
		if (EnumHasAnyFlags(Options, Verse::EDebugCallstackOptions::TruncateStack) && Depth >= Verse::CVarTruncatedCallstackMaxDepth.GetValueOnAnyThread())
		{
			break;
		}

		// Figure out the source locus of this stack frame
		TOptional<FSolarisDebugDatabase::FTracepoint> Tracepoint;
		FFoundFunction FoundFunction = FindFunction(SolarisFrame.Scope);
		if (FoundFunction)
		{
			FSolarisDebugDatabase::ETracepointId TracepointId = FindLastTracepointBeforeByteCodeOffset(FoundFunction.Id, SolarisFrame.ByteCodeOffset);
			if (TracepointId != FSolarisDebugDatabase::ETracepointId::Unspecified)
			{
				Tracepoint = GetTracepoint(TracepointId);
			}
		}

		FSolMethodDiagnosticLocus DiagnosticEntry;
		if (Tracepoint)
		{
			const uLang::CUTF8String& SnippetPath = GetSnippetPath(Tracepoint->SnippetId);
			FName VersePackageName = GetVersePackageName(Tracepoint->SnippetId);
			uLang::CUTF8String ClientPath;
			if (EnumHasAnyFlags(Options, Verse::EDebugCallstackOptions::UseRelativeSourcePaths))
			{
				// SnippetPath should generally be relative to the package root, but FSolIdeDataSource has no
				// package root and generally provides absolute paths.
				ClientPath = uLang::FilePathUtils::IsPathRelative(SnippetPath)
					? SnippetPath
					: uLang::FilePathUtils::GetFileName(SnippetPath);
			}
			else
			{
				ClientPath = MapPathToClient(VersePackageName, SnippetPath);
			}
			DiagnosticEntry.Location.FilePath = (ClientPath.IsFilled() ? &ClientPath : &SnippetPath)->AsCString();
			DiagnosticEntry.FunctionName = FULangConversionUtils::ULangStrToFString(FoundFunction.Name);
			checkf(!DiagnosticEntry.FunctionName.IsEmpty(), TEXT("Encountered an empty function name!"));
			// Tracepoint->Locus is a uLang::STextPosition; these have row and column values starting from zero.
			// DiagnosticEntry.Location is a FSolDiagnosticLocus, which are numbered starting from one.
			DiagnosticEntry.Location.RowSpan = FIntPoint(Tracepoint->Locus._Row + 1, Tracepoint->Locus._Row + 2);
			DiagnosticEntry.Location.ColSpan = FIntPoint(Tracepoint->Locus._Column + 1, Tracepoint->Locus._Column + 2);
		}
		else
		{
			DiagnosticEntry.Location.FilePath = TEXT("Unknown");
			TStringBuilder<128> FunctionNameBuilder;
			if (SolarisFrame.Scope)
			{
				FunctionNameBuilder.Appendf(TEXT("%s (Unknown source)"), *SolarisFrame.Scope->GetFullGroupName(false));
			}
			else
			{
				FunctionNameBuilder.Append(TEXT("Unknown"));
			}
			DiagnosticEntry.FunctionName = FunctionNameBuilder;
		}

		ESolarisAddDiagnosticResult PushResult = AddDiagnosticEntry(MoveTemp(DiagnosticEntry));
		if (PushResult == ESolarisAddDiagnosticResult::Terminate)
		{
			break;
		}
		else if (PushResult == ESolarisAddDiagnosticResult::Continue)
		{
			++Depth;
		}
	}

	if (bVerseGetDebugCallstackShouldDumpTimeTaken)
	{
		const double ElapsedMilliseconds = (FPlatformTime::Seconds() - StartTime) * 1000;
		UE_LOGF(LogSolarisDebugDatabase, Log, "FSolarisDebugDatabase::GetDebugCallstack took %.1f ms", ElapsedMilliseconds);
	}

	return true;
#else // DO_BLUEPRINT_GUARD
	return false;
#endif // DO_BLUEPRINT_GUARD
}

uLang::CUTF8String FSolarisDebugDatabase::DemangleTaskName(const FString& PotentiallyMangledName)
{
	if (PotentiallyMangledName.StartsWith(Verse::FPackageName::TaskUClassPrefix))
	{
		FString WithoutPrefix = PotentiallyMangledName.RightChop(8);
		FString ClassName;
		FString MangledFunctionName;
		if (!WithoutPrefix.Split(TEXT("$"), &ClassName, &MangledFunctionName, ESearchCase::CaseSensitive))
		{
			return DemangleFunctionName(WithoutPrefix);
		}
		else
		{
			return DemangleFunctionName(MangledFunctionName);
		}
	}
	else
	{
		return FULangConversionUtils::FStringToULangStr(PotentiallyMangledName);
	}
}

uLang::CUTF8String FSolarisDebugDatabase::DemangleFunctionName(const FString& MangledName)
{
	FString VerseName = Verse::Names::UEFuncToVerseName(MangledName);
	return FULangConversionUtils::FStringToULangStr(VerseName);
}

int32 FSolarisDebugDatabase::GetNewPackageIndex() const
{
	int32 SlotIndex = Packages.IndexOfByKey(nullptr);
	if (SlotIndex == INDEX_NONE)
	{
		SlotIndex = Packages.Num();
	}
	return SlotIndex;
}

FName FSolarisDebugDatabase::GetVersePackageNameByPackageIndex(int32 PackageIndex) const
{
	return Verse::FPackageName::GetVersePackageNameFromUPackagePath(Packages[PackageIndex]->GetOutermost()->GetFName());
}

void FSolarisDebugDatabase::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObjects(Packages);
}
