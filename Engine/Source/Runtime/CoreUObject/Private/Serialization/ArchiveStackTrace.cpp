// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Serialization/ArchiveStackTrace.h"
#include "Serialization/ArchiveStackTraceInternal.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"
#include "UObject/ObjectMacros.h"
#include "UObject/StrProperty.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/UnrealType.h"
#include "HAL/PlatformStackWalk.h"
#include "Serialization/AsyncLoading.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceHelper.h"
#include "Serialization/StaticMemoryReader.h"
#include "UObject/PropertyTempVal.h"
#include "UObject/LinkerLoad.h"
#include "Serialization/LargeMemoryReader.h"
#include "UObject/LinkerManager.h"
#include "Misc/PackageName.h"
#include "Templates/UniquePtr.h"
#include "UObject/UObjectGlobals.h"
#include "Misc/ScopeExit.h"
#include "Compression/CompressionUtil.h"
#include "Serialization/ZenPackageHeader.h"
#include "UObject/PropertyOptional.h"

DEFINE_LOG_CATEGORY_STATIC(LogArchiveDiff, Log, All);

#if !NO_LOGGING
/** Helper class that holds runtime generated constants for log output formatting */
struct FDiffFormatHelper
{
public:
	const TCHAR* const Indent;
	const TCHAR* const LineTerminator;

	FDiffFormatHelper()
		: Indent(FCString::Spc(FOutputDeviceHelper::FormatLogLine(ELogVerbosity::Warning, LogArchiveDiff.GetCategoryName(), TEXT(""), GPrintLogTimes).Len()))
		, LineTerminator(TEXT("\n")) // because LINE_TERMINATOR doesn't work well wit EC
	{}
	static FDiffFormatHelper& Get()
	{
		static FDiffFormatHelper Instance;
		return Instance;
	}
};
#endif // !NO_LOGGING

class FIgnoreDiffManager
{
	int32 IgnoreCount = 0;
	int32 DisabledCount = 0;

public:
	FIgnoreDiffManager() = default;
	void Push()
	{
		IgnoreCount++;
	}
	void Pop()
	{
		IgnoreCount--;
		check(IgnoreCount >= 0);
	}
	bool ShouldIgnoreDiff() const
	{
		return !!IgnoreCount;
	}
	void PushDisabled()
	{
		DisabledCount++;
	}
	void PopDisabled()
	{
		DisabledCount--;
		check(DisabledCount >= 0);
	}
	bool ShouldBypassDiff() const
	{
		return !!DisabledCount;
	}
};

thread_local FIgnoreDiffManager GIgnoreDiffManager;

FArchiveStackTraceIgnoreScope::FArchiveStackTraceIgnoreScope(bool bInIgnore /* = true */)
	: bIgnore(bInIgnore)
{
	if (bIgnore)
	{
		GIgnoreDiffManager.Push();
	}
}
FArchiveStackTraceIgnoreScope::~FArchiveStackTraceIgnoreScope()
{
	if (bIgnore)
	{
		GIgnoreDiffManager.Pop();
	}
}

FArchiveStackTraceDisabledScope::FArchiveStackTraceDisabledScope()
{
	GIgnoreDiffManager.PushDisabled();
}

FArchiveStackTraceDisabledScope::~FArchiveStackTraceDisabledScope()
{
	GIgnoreDiffManager.PopDisabled();
}

namespace UE::ArchiveStackTrace
{

bool LoadPackageIntoMemory(const TCHAR* InFilename, UE::ArchiveStackTrace::FPackageData& OutPackageData,
	TUniquePtr<uint8, FDeleteByFree>& OutLoadedBytes)
{
	TUniquePtr<FArchive> UAssetFileArchive(IFileManager::Get().CreateFileReader(InFilename));
	if (!UAssetFileArchive || UAssetFileArchive->TotalSize() == 0)
	{
		// The package doesn't exist on disk
		OutLoadedBytes.Reset();
		OutPackageData.Data = nullptr;
		OutPackageData.Size = 0;
		OutPackageData.HeaderSize = 0;
		OutPackageData.StartOffset = 0;
		return false;
	}
	else
	{
		// Handle EDL packages (uexp files)
		TUniquePtr<FArchive> ExpFileArchive = nullptr;
		OutPackageData.Size = UAssetFileArchive->TotalSize();
		{
			FString UExpFilename = FPaths::ChangeExtension(InFilename, TEXT("uexp"));
			ExpFileArchive.Reset(IFileManager::Get().CreateFileReader(*UExpFilename));
			if (ExpFileArchive)
			{
				// The header size is the current package size
				OutPackageData.HeaderSize = OutPackageData.Size;
				// Grow the buffer size to append the uexp file contents
				OutPackageData.Size += ExpFileArchive->TotalSize();
			}
		}
		OutLoadedBytes.Reset(reinterpret_cast<uint8*>(FMemory::Malloc(OutPackageData.Size)));
		OutPackageData.Data = OutLoadedBytes.Get();
		UAssetFileArchive->Serialize(OutPackageData.Data, UAssetFileArchive->TotalSize());

		if (ExpFileArchive)
		{
			// If uexp file is present, append its contents at the end of the buffer
			ExpFileArchive->Serialize(OutPackageData.Data + OutPackageData.HeaderSize, ExpFileArchive->TotalSize());
		}
	}

	return true;
}

void ForceKillPackageAndLinker(FLinkerLoad* Linker)
{
	UPackage* Package = Linker->LinkerRoot;
	Linker->Detach();
	FLinkerManager::Get().RemoveLinker(Linker);
	if (Package)
	{
		Package->ClearPackageFlags(PKG_ContainsMapData | PKG_ContainsMap);
		Package->MarkAsGarbage();
	}
}

bool ShouldIgnoreDiff()
{
	return GIgnoreDiffManager.ShouldIgnoreDiff();
}
bool ShouldBypassDiff()
{
	return GIgnoreDiffManager.ShouldBypassDiff();
}

const TCHAR* const IndentToken = TEXT("%DWA%    ");
const TCHAR* const NewLineToken = TEXT("%DWA%\n");
static const ANSICHAR* const DebugDataStackMarker = "\r\nDebugDataStack:\r\n";

FCallstacks::FCallstackData::FCallstackData(TUniquePtr<ANSICHAR[]>&& InCallstack, uint32 InCppCallstackHash, UObject* InSerializedObject, FProperty* InSerializedProperty)
	: Callstack(MoveTemp(InCallstack))
	, SerializedObject(InSerializedObject)
	, SerializedProp(InSerializedProperty)
	, CppCallstackHash(InCppCallstackHash)
{
}

FString FCallstacks::FCallstackData::ToString(const TCHAR* CallstackCutoffText) const
{
	FString HumanReadableString;

	FString StackTraceText = Callstack.Get();
	if (CallstackCutoffText != nullptr)
	{
		// If the cutoff string is provided, remove all functions starting with the one specified in the cutoff string
		int32 CutoffIndex = StackTraceText.Find(CallstackCutoffText, ESearchCase::CaseSensitive);
		if (CutoffIndex > 0)
		{
			CutoffIndex = StackTraceText.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromEnd, CutoffIndex - 1);
			if (CutoffIndex > 0)
			{
				StackTraceText = StackTraceText.Left(CutoffIndex + 1);
			}
		}
	}

	TArray<FString> StackLines;
	StackTraceText.ParseIntoArrayLines(StackLines);
	for (FString& StackLine : StackLines)
	{
		if (StackLine.StartsWith(TEXT("0x")))
		{
			int32 CutoffIndex = StackLine.Find(TEXT(" "), ESearchCase::CaseSensitive);
			if (CutoffIndex >= -1 && CutoffIndex < StackLine.Len() - 2)
			{
				StackLine.MidInline(CutoffIndex + 1, MAX_int32, EAllowShrinking::No);
			}
		}
		HumanReadableString += IndentToken;
		HumanReadableString += StackLine;
		HumanReadableString += NewLineToken;
	}

	FString ObjectName = GetObjectName();
	if (!ObjectName.IsEmpty())
	{
		HumanReadableString += NewLineToken;
		HumanReadableString += IndentToken;
		HumanReadableString += TEXT("Serialized Object: ");
		HumanReadableString += ObjectName;
		HumanReadableString += NewLineToken;
	}
	FString PropertyName = GetPropertyName();
	if (!PropertyName.IsEmpty())
	{
		if (ObjectName.IsEmpty())
		{
			HumanReadableString += NewLineToken;
		}
		HumanReadableString += IndentToken;
		HumanReadableString += TEXT("Serialized Property: ");
		HumanReadableString += PropertyName;
		HumanReadableString += NewLineToken;
	}
	return HumanReadableString;
}

TRefCountPtr<FCallstacks::FCallstackData> FCallstacks::FCallstackData::Clone() const
{
	TUniquePtr<ANSICHAR[]> CallstackCopy;
	if (Callstack)
	{
		if (const int32 Len = FCStringAnsi::Strlen(Callstack.Get()); Len > 0)
		{
			CallstackCopy = MakeUnique<ANSICHAR[]>(Len + 1);
			FMemory::Memcpy(CallstackCopy.Get(), Callstack.Get(), Len + 1);
		}
	}

	TRefCountPtr<FCallstackData> Clone = new FCallstackData(MoveTemp(CallstackCopy),
		CppCallstackHash, SerializedObject, SerializedProp);

	return Clone;
}

FCallstackKey FCallstacks::FCallstackData::GetKey() const
{
	return FCallstackKey{ SerializedObject, SerializedProp, CppCallstackHash };
}

FString FCallstacks::FCallstackData::GetObjectName() const
{
	return SerializedObject ? SerializedObject->GetFullName() : FString();
}

FString FCallstacks::FCallstackData::GetPropertyName() const
{
	return SerializedProp ? SerializedProp->GetFullName() : FString();
}

FString FCallstacks::FCallstackData::GetDebugDataStackText() const
{
	const FString FullStackText = Callstack.Get();
	const int32 DebugDataIndex = FullStackText.Find(ANSI_TO_TCHAR(DebugDataStackMarker), ESearchCase::CaseSensitive);
	if (DebugDataIndex > 0)
	{
		return FullStackText.RightChop(DebugDataIndex + 2);
	}
	return FString();
}

FCallstacks::FCallstacks()
	: PreviousCppCallstackHash(MAX_uint32)
	, bCppCallstackDirty(true)
	, EndOffset(0)
{
	StackTrace = MakeUnique<ANSICHAR[]>(StackTraceSize);
	StackTrace[0] = 0;
	// We create one entry in CallstackAtOffsetMap for every Serialize call,
	// and one entry in UniqueCallstacks for every unique callstack key in those Serialize calls.
	// This adds up to hundreds or thousands of entries for most packages. Reserve a large constant
	// initial size to avoid the reallocation costs on the first 1000 entries.
	CallstackAtOffsetMap.Reserve(1000);
	UniqueCallstacks.Reserve(1000);
}

void FCallstacks::Reset()
{
	CallstackAtOffsetMap.Reset();
	UniqueCallstacks.Reset();
	bCppCallstackDirty = true;
	PreviousCppCallstackHash = MAX_uint32;
	StackTrace[0] = 0;
	EndOffset = 0;
}

TRefCountPtr<FCallstacks::FCallstackData> FCallstacks::AddUniqueCallstack(const FCallstackKey& Key)
{
	TRefCountPtr<FCallstackData>& Existing = UniqueCallstacks.FindOrAdd(Key);
	if (!Existing)
	{
		TUniquePtr<ANSICHAR[]> NewCallstack;
		if (StackTrace.Get()[0] != '\0')
		{
			const int32 Len = FCStringAnsi::Strlen(StackTrace.Get()) + 1;
			NewCallstack = MakeUnique<ANSICHAR[]>(Len);
			FCStringAnsi::Strncpy(NewCallstack.Get(), StackTrace.Get(), Len);
		}
		Existing = new FCallstackData(MoveTemp(NewCallstack), Key.CppCallstackHash,
			Key.SerializedObject, Key.SerializedProperty);
	}
	return Existing;
}

void FCallstacks::Add(
	int64 Offset,
	int64 Length,
	UObject* SerializedObject,
	FProperty* SerializedProperty,
	TArrayView<const FName> DebugDataStack,
	bool bIsCollectingCallstacks,
	bool bCollectCurrentCallstack,
	int32 StackIgnoreCount)
{
	if (UE::ArchiveStackTrace::ShouldBypassDiff())
	{
		return;
	}
	++StackIgnoreCount;

	const int64 CurrentOffset = Offset;
	EndOffset = FMath::Max(EndOffset, CurrentOffset + Length); 

	const bool bShouldCollectCallstack = bIsCollectingCallstacks && bCollectCurrentCallstack && !UE::ArchiveStackTrace::ShouldIgnoreDiff();
	if (bShouldCollectCallstack)
	{
		StackTrace[0] = '\0';
		FPlatformStackWalk::StackWalkAndDump(StackTrace.Get(), StackTraceSize, StackIgnoreCount);
		//if we have a debug name stack, plaster it onto the end of the current stack buffer so that it's a part of the unique stack entry.
		if (DebugDataStack.Num() > 0)
		{
			FCStringAnsi::StrncatTruncateDest(StackTrace.Get(), StackTraceSize, DebugDataStackMarker);

			const FString SubIndent = FString(IndentToken) + FString(TEXT("    "));

			bool bIsIndenting = true;
			for (const auto& DebugData : DebugDataStack)
			{
				if (bIsIndenting)
				{
					FCStringAnsi::StrncatTruncateDest(StackTrace.Get(), StackTraceSize, TCHAR_TO_ANSI(*SubIndent));
				}

				ANSICHAR DebugName[NAME_SIZE];
				DebugData.GetPlainANSIString(DebugName);
				FCStringAnsi::StrncatTruncateDest(StackTrace.Get(), StackTraceSize, DebugName);

				//these are special-cased, as we assume they'll be followed by object/property names and want the names on the same line for readability's sake.
				const bool bIsPropertyLabel = (DebugData == TEXT("SerializeScriptProperties") || DebugData == TEXT("PropertySerialize") || DebugData == TEXT("SerializeTaggedProperty"));
				const ANSICHAR* const LineEnd = bIsPropertyLabel ? ": " : "\r\n";
				FCStringAnsi::StrncatTruncateDest(StackTrace.Get(), StackTraceSize, LineEnd);
				bIsIndenting = !bIsPropertyLabel;
			}
		}
		bCppCallstackDirty = true;
	}
	else
	{
		bCppCallstackDirty = StackTrace[0] != '\0';
		StackTrace[0] = '\0';
	}

	FCallstackKey CallstackKey;
	CallstackKey.SerializedObject = SerializedObject;
	CallstackKey.SerializedProperty = SerializedProperty;
	if (bCppCallstackDirty)
	{
		CallstackKey.CppCallstackHash = FCrc::StrCrc32(StackTrace.Get());
		bCppCallstackDirty = false;
		PreviousCppCallstackHash = CallstackKey.CppCallstackHash;
	}
	else
	{
		CallstackKey.CppCallstackHash = PreviousCppCallstackHash;
	}
	TRefCountPtr<FCallstackData> CallstackData = AddUniqueCallstack(CallstackKey);

	bool bSuppressLogging = UE::ArchiveStackTrace::ShouldIgnoreDiff();
	FCallstackAtOffset NewBlock{ CurrentOffset, Length, CurrentOffset, Length, CallstackData, bSuppressLogging };
	FCallstackAtOffset* LastBlock = CallstackAtOffsetMap.Num() ? &CallstackAtOffsetMap.Last() : nullptr;
	if (!LastBlock || CurrentOffset >= LastBlock->Offset + LastBlock->Length)
	{
		// New block serialized at the end of archive buffer
		CallstackAtOffsetMap.Add(NewBlock);
	}
	else
	{
		// This happens after a Seek(). We need to modify or replace the old block that covered the range written
		// by this new Serialize call.
		const int32 OldBlockIndex = GetCallstackIndexAtOffset(CurrentOffset);
		check(OldBlockIndex != -1);

		FCallstackAtOffset* OldBlock = &CallstackAtOffsetMap[OldBlockIndex];

		int64 OldEnd = OldBlock->Offset + OldBlock->Length;
		int64 NewEnd = NewBlock.Offset + NewBlock.Length;
		if (OldEnd <= NewEnd)
		{
			// The new block overwrites the end of the old block, and possibly overwrites blocks after it
			check(OldBlock->Offset <= NewBlock.Offset); // GetCallstackIndexAtOffset guarantees this
			bool bNewEntirelyContainsOld = OldBlock->Offset == NewBlock.Offset;
			int32 StartRemoveIndex;
			if (bNewEntirelyContainsOld)
			{
				// The new block completely overwrites the old block; delete the old block and replace it with the
				// the new block. Still need to check whether new also overwrites old blocks after the first.
				*OldBlock = NewBlock;
				StartRemoveIndex = OldBlockIndex + 1;
			}
			else
			{
				// The new block does not overwrite the old block, so keep the old block, clamp it to end at the
				// new block, and add the new block after it. Still need to check whether new also overwrites old
				// blocks after the first.
				// There might be a gap in between the end of old block and the beginning of the new block. This
				// can occur when we are not recording every serialize call. Leave the old block unmodified in
				// that case.
				if (OldEnd > NewBlock.Offset)
				{
					OldBlock->Length = NewBlock.Offset - OldBlock->Offset;
				}
				CallstackAtOffsetMap.Insert(NewBlock, OldBlockIndex + 1);
				OldBlock = nullptr; // Our pointer for OldBlock is now possibly invalidated by reallocation.
				StartRemoveIndex = OldBlockIndex + 2;
			}
			int32 EndRemoveIndex = StartRemoveIndex;
			while (EndRemoveIndex < CallstackAtOffsetMap.Num())
			{
				OldBlock = &CallstackAtOffsetMap[EndRemoveIndex];
				if (OldBlock->Offset >= NewEnd)
				{
					break;
				}
				OldEnd = OldBlock->Offset + OldBlock->Length;
				if (OldEnd > NewEnd)
				{
					// The beginning of this followup block is overwritten by the new block; shorten it
					OldBlock->Length = OldEnd - NewEnd;
					OldBlock->Offset = NewEnd;
					break;
				}
				else
				{
					// This followup block is completely inside the new block; mark it for delete and move to next.
					++EndRemoveIndex;
				}
			}
			if (EndRemoveIndex > StartRemoveIndex)
			{
				CallstackAtOffsetMap.RemoveAt(StartRemoveIndex, EndRemoveIndex - StartRemoveIndex,
					EAllowShrinking::No);
			}
		}
		else // OldEnd > NewEnd
		{
			// The new block is completely inside the old block, which extends after it. Shorten the beginning of
			// the old block, and add an additional new block containing the portion of the old block that extends
			// after the new block.
			FCallstackAtOffset SegmentAfterNewBlock = *OldBlock;
			SegmentAfterNewBlock.Offset = NewEnd;
			SegmentAfterNewBlock.Length = OldEnd - NewEnd;
			OldBlock->Length = NewBlock.Offset - OldBlock->Offset;
			CallstackAtOffsetMap.Insert(NewBlock, OldBlockIndex + 1);
			CallstackAtOffsetMap.Insert(SegmentAfterNewBlock, OldBlockIndex + 2);
			OldBlock = nullptr; // Our pointer for OldBlock is now possibly invalidated by reallocation.
		}
	}
}

int32 FCallstacks::GetCallstackIndexAtOffset(int64 Offset, int32 MinOffsetIndex, int64* OutOffsetEnd) const
{
	if (Offset < 0 || Offset >= EndOffset || MinOffsetIndex >= CallstackAtOffsetMap.Num())
	{
		if (OutOffsetEnd)
		{
			(*OutOffsetEnd) = -1;
		}
		return -1;
	}

	// Find the index of the offset the InOffset maps to
	int32 OffsetForCallstackIndex = -1;
	MinOffsetIndex = FMath::Max(MinOffsetIndex, 0);
	int32 MaxOffsetIndex = CallstackAtOffsetMap.Num() - 1;

	// Binary search
	for (; MinOffsetIndex <= MaxOffsetIndex; )
	{
		int32 SearchIndex = (MinOffsetIndex + MaxOffsetIndex) / 2;
		if (CallstackAtOffsetMap[SearchIndex].Offset < Offset)
		{
			MinOffsetIndex = SearchIndex + 1;
		}
		else if (CallstackAtOffsetMap[SearchIndex].Offset > Offset)
		{
			MaxOffsetIndex = SearchIndex - 1;
		}
		else
		{
			OffsetForCallstackIndex = SearchIndex;
			break;
		}
	}
	
	if (OffsetForCallstackIndex == -1)
	{
		// We didn't find the exact offset value so let's try to find the first one that is lower than the requested one
		MinOffsetIndex = FMath::Min(MinOffsetIndex, CallstackAtOffsetMap.Num() - 1);
		for (int32 FirstLowerOffsetIndex = MinOffsetIndex; FirstLowerOffsetIndex >= 0; --FirstLowerOffsetIndex)
		{
			if (CallstackAtOffsetMap[FirstLowerOffsetIndex].Offset < Offset)
			{
				OffsetForCallstackIndex = FirstLowerOffsetIndex;
				break;
			}
		}
		if (OffsetForCallstackIndex != -1)
		{
			check(CallstackAtOffsetMap[OffsetForCallstackIndex].Offset < Offset);
			check(OffsetForCallstackIndex == (CallstackAtOffsetMap.Num() - 1) || CallstackAtOffsetMap[OffsetForCallstackIndex + 1].Offset > Offset);
		}
	}

	if (OutOffsetEnd)
	{
		if (OffsetForCallstackIndex != -1)
		{
			(*OutOffsetEnd) = CallstackAtOffsetMap[OffsetForCallstackIndex].Offset + CallstackAtOffsetMap[OffsetForCallstackIndex].Length - 1;
		}
		else
		{
			(*OutOffsetEnd) = -1;
		}
	}

	return OffsetForCallstackIndex;
}

void FCallstacks::RemoveRange(int64 StartOffset, int64 Length)
{
	CallstackAtOffsetMap.RemoveAll([StartOffset, Length](const FCallstackAtOffset& Entry)
		{
			return StartOffset <= Entry.Offset && Entry.Offset < StartOffset + Length;
		});
}

void FCallstacks::Append(const FCallstacks& Other, int64 OtherStartOffset)
{
	for (const FCallstackAtOffset& OtherOffset : Other.CallstackAtOffsetMap)
	{
		FCallstackAtOffset& New = CallstackAtOffsetMap.Add_GetRef(OtherOffset);
		New.Offset += OtherStartOffset;
		New.SerializeCallOffset += OtherStartOffset;
		if (New.Callstack)
		{
			FCallstackKey Key = New.Callstack->GetKey();
			TRefCountPtr<FCallstackData>& Existing = UniqueCallstacks.FindOrAdd(Key);
			if (!Existing)
			{
				Existing = New.Callstack->Clone();
			}
			New.Callstack = Existing;
		}
	}

	CallstackAtOffsetMap.Sort([](const FCallstackAtOffset& LHS,const FCallstackAtOffset& RHS)
	{
		return LHS.Offset < RHS.Offset;
	});

	EndOffset = FMath::Max(EndOffset, Other.EndOffset + OtherStartOffset);
}

} // namespace UE::ArchiveStackTrace

FArchiveStackTraceReader::FSerializeData::FSerializeData(int64 InOffset, int64 InSize, UObject* InObject, FProperty* InProperty)
: Offset(InOffset)
, Size(InSize)
, Count(1)
, Object(InObject)
, PropertyName(InProperty->GetFName())
, FullPropertyName(GetFullNameSafe(InProperty))
{}

FArchiveStackTraceReader::FArchiveStackTraceReader(const TCHAR* InFilename, const uint8* InData, const int64 Num)
	: FLargeMemoryReader(InData, Num, ELargeMemoryReaderFlags::TakeOwnership, InFilename)
	, ThreadContext(FUObjectThreadContext::Get())
{

}

void FArchiveStackTraceReader::Serialize(void* OutData, int64 Num)
{
	bool bAddData = true;
	FSerializeData NewData(Tell(), Num, ThreadContext.GetSerializeContext()->SerializedObject, GetSerializedProperty());
	if (SerializeTrace.Num())
	{
		FSerializeData& Last = SerializeTrace.Last();
		if (NewData.IsContiguousSerialization(Last))
		{
			SerializeTrace.Add(NewData);
		}
		else
		{
			Last.Size += Num;
			Last.Count++;
		}
	}
	else
	{		
		SerializeTrace.Add(NewData);
	} 
	FLargeMemoryReader::Serialize(OutData, Num);
}

FArchiveStackTraceReader* FArchiveStackTraceReader::CreateFromFile(const TCHAR* InFilename)
{
	FArchiveStackTraceReader* Reader = nullptr;
	TUniquePtr<uint8, UE::ArchiveStackTrace::FDeleteByFree> PackageBytes;
	UE::ArchiveStackTrace::FPackageData PackageData;
	if (UE::ArchiveStackTrace::LoadPackageIntoMemory(InFilename, PackageData, PackageBytes))
	{
		Reader = new FArchiveStackTraceReader(InFilename, PackageBytes.Release(), PackageData.Size);
	}
	return Reader;
}
