// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderLibrary/Dictionary/Desktop/ShaderDictionaryDecoderWin32.h"

#if PLATFORM_WINDOWS

#include "ShaderCodeLibrary.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

inline constexpr int64 GDictionaryMappedOutputBytes = 16ll * 1024 * 1024;

using FVirtualAlloc2  = PVOID (WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, void*, ULONG);
using FMapViewOfFile3 = PVOID (WINAPI*)(HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, void*, ULONG);

struct FDictionaryMappingAPI
{
	FVirtualAlloc2  VirtualAlloc2  = nullptr;
	FMapViewOfFile3 MapViewOfFile3 = nullptr;
};

static FDictionaryMappingAPI LoadDictionaryMappingApi()
{
	FDictionaryMappingAPI API;
	
	if (HMODULE Kernel = GetModuleHandleW(L"kernelbase.dll"))
	{
		API.VirtualAlloc2 = reinterpret_cast<FVirtualAlloc2>(FPlatformProcess::GetDllExport(Kernel, TEXT("VirtualAlloc2")));
		API.MapViewOfFile3 = reinterpret_cast<FMapViewOfFile3>(FPlatformProcess::GetDllExport(Kernel, TEXT("MapViewOfFile3")));
	}

	return API;
}

static const FDictionaryMappingAPI& GetDictionaryMappingApi()
{
	static const FDictionaryMappingAPI API = LoadDictionaryMappingApi();
	return API;
}

static void* CreateDictionarySection(TConstArrayView<uint8> Dictionary)
{
	const uint64 Bytes = Dictionary.Num();
	HANDLE Section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, static_cast<DWORD>(Bytes >> 32), static_cast<DWORD>(Bytes), nullptr);
	if (!Section)
	{
		return nullptr;
	}

	void* View = MapViewOfFile(Section, FILE_MAP_WRITE, 0, 0, Bytes);
	if (!View)
	{
		CloseHandle(Section);
		return nullptr;
	}

	// TODO: Double residency, could avoid it
	FMemory::Memcpy(View, Dictionary.GetData(), Bytes);
	UnmapViewOfFile(View);

	return Section;
}

FShaderDictionaryDecoderWin32::~FShaderDictionaryDecoderWin32()
{
	ReleaseMapping();
}

void FShaderDictionaryDecoderWin32::Initialize(TConstArrayView<uint8> InDictionary, int32 SlotCount)
{
	DictionaryBytes = InDictionary.Num();
	
	// Placeholders split on the allocation granularity, anything else takes the copied slots
	const uint64 Granularity = FPlatformMemory::GetConstants().OsAllocationGranularity;
	const bool bAligned = Granularity > 0 && DictionaryBytes % Granularity == 0 && GDictionaryMappedOutputBytes % Granularity == 0;

	// One copy of the dictionary pages, mapped in front of every slot
	Section = bAligned ? CreateDictionarySection(InDictionary) : nullptr;
	for (int32 i = 0; Section && i < SlotCount; i++)
	{
		TUniquePtr<FMappedSlot>& Slot = MappedSlots.Add_GetRef(MakeUnique<FMappedSlot>());
		if (!CreateMappedSlot(*Slot))
		{
			ReleaseMapping();
			break;
		}
	}

	if (Section)
	{
		UE_LOGF(LogShaderLibrary, Display, "Group dictionary decodes through %d mapped slots", MappedSlots.Num());
		return;
	}

	// Without the mapping every slot keeps its own copy
	FShaderDictionaryDecoderGeneric::Initialize(InDictionary, SlotCount);
}

bool FShaderDictionaryDecoderWin32::Decompress(uint8* Out, int64 OutSize, const uint8* Compressed, int64 CompressedSize)
{
	// Fallback
	if (!Section)
	{
		return FShaderDictionaryDecoderGeneric::Decompress(Out, OutSize, Compressed, CompressedSize);
	}

	// A free mapped slot decodes without copying the dictionary
	if (OutSize <= GDictionaryMappedOutputBytes)
	{
		for (const TUniquePtr<FMappedSlot>& Slot : MappedSlots)
		{
			if (!Slot->Lock.TryLock())
			{
				continue;
			}

			// Output pages commit on first use and stay
			// TODO: We could trim it, if needed
			uint8* Output = Slot->Base + DictionaryBytes;
			if (OutSize > Slot->Committed && !VirtualAlloc(Output, OutSize, MEM_COMMIT, PAGE_READWRITE))
			{
				Slot->Lock.Unlock();
				break;
			}

			Slot->Committed = FMath::Max(Slot->Committed, OutSize);
			const bool bDecoded = DecodeBehindDictionary(Slot->Base, DictionaryBytes, OutSize, Compressed, CompressedSize);
			if (bDecoded)
			{
				FMemory::Memcpy(Out, Output, OutSize);
			}

			Slot->Lock.Unlock();

			return bDecoded;
		}
	}

	// Every slot busy, or the output too large or not committable, a transient copy read from the shared pages
	TArray64<uint8> Transient;

	return DecompressIntoBuffer(MappedSlots[0]->Base, DictionaryBytes, Transient, Out, OutSize, Compressed, CompressedSize);
}

bool FShaderDictionaryDecoderWin32::CreateMappedSlot(FMappedSlot& Slot)
{
	const FDictionaryMappingAPI& Api = GetDictionaryMappingApi();
	if (!Api.VirtualAlloc2 || !Api.MapViewOfFile3)
	{
		return false;
	}

	// One placeholder for the dictionary and the output
	uint8* Base = static_cast<uint8*>(Api.VirtualAlloc2(nullptr, nullptr, DictionaryBytes + GDictionaryMappedOutputBytes, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0));
	if (!Base)
	{
		return false;
	}

	// Split it, the shared pages replace the front
	CA_SUPPRESS(28160)
	CA_SUPPRESS(6333)
	if (!VirtualFree(Base, DictionaryBytes, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER))
	{
		VirtualFree(Base, 0, MEM_RELEASE);
		return false;
	}

	if (Api.MapViewOfFile3(Section, GetCurrentProcess(), Base, 0, DictionaryBytes, MEM_REPLACE_PLACEHOLDER, PAGE_READONLY, nullptr, 0) != Base)
	{
		// Both halves are their own placeholders, the back one first so the base stays valid
		VirtualFree(Base + DictionaryBytes, 0, MEM_RELEASE);
		VirtualFree(Base, 0, MEM_RELEASE); //-V586
		return false;
	}

	// Output pages behind it, committed on use
	if (Api.VirtualAlloc2(nullptr, Base + DictionaryBytes, GDictionaryMappedOutputBytes, MEM_RESERVE | MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE, nullptr, 0) != Base + DictionaryBytes)
	{
		UnmapViewOfFile(Base);
		VirtualFree(Base + DictionaryBytes, 0, MEM_RELEASE);
		return false;
	}

	Slot.Base = Base;

	return true;
}

void FShaderDictionaryDecoderWin32::ReleaseMapping()
{
	for (const TUniquePtr<FMappedSlot>& Slot : MappedSlots)
	{
		if (Slot->Base)
		{
			UnmapViewOfFile(Slot->Base);
			VirtualFree(Slot->Base + DictionaryBytes, 0, MEM_RELEASE);
		}
	}

	MappedSlots.Empty();

	if (Section)
	{
		CloseHandle(Section);
		Section = nullptr;
	}
}

#endif // PLATFORM_WINDOWS
