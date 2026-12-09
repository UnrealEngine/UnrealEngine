// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sorting/ScratchStructArray.h"

#include "HAL/UnrealMemory.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Tasks/Task.h"

namespace UE::Editor::DataStorage::QueryStack::Sorting
{
	FScratchStructArray::~FScratchStructArray()
	{
		Reset();
	}

	FScratchStructArray::FScratchStructArray(FScratchStructArray&& Other)
		: ScriptStruct(Other.ScriptStruct)
		, Data(Other.Data)
		, Stride(Other.Stride)
		, Count(Other.Count)
	{
		Other.ScriptStruct = nullptr;
		Other.Data = nullptr;
		Other.Stride = 0;
		Other.Count = 0;
	}

	FScratchStructArray& FScratchStructArray::operator=(FScratchStructArray&& Other)
	{
		if (this != &Other)
		{
			Reset();

			ScriptStruct = Other.ScriptStruct;
			Data = Other.Data;
			Stride = Other.Stride;
			Count = Other.Count;

			Other.ScriptStruct = nullptr;
			Other.Data = nullptr;
			Other.Stride = 0;
			Other.Count = 0;
		}
		return *this;
	}

	void FScratchStructArray::Initialize(TNotNull<const UScriptStruct*> InScriptStruct, int32 InCount)
	{
		checkf(InCount >= 0, TEXT("A scratch struct array can't be initialized with a negative count of %i."), InCount);
		checkf(InScriptStruct->RefLink == nullptr && (InScriptStruct->StructFlags & STRUCT_AddStructReferencedObjects) == 0,
			TEXT("Scratch struct '%s' contains object references, which are never traced for garbage collection while stored here."),
			*InScriptStruct->GetPathName());

		Reset();

		ScriptStruct = InScriptStruct;
		Stride = InScriptStruct->GetStructureSize();
		Count = InCount;

		if (InCount > 0)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE("[TEDS Sorting] Initialize scratch");

			Data = static_cast<uint8*>(FMemory::Malloc(static_cast<SIZE_T>(InCount) * Stride, static_cast<uint32>(InScriptStruct->GetMinAlignment())));
			InScriptStruct->InitializeStruct(Data, InCount);
		}
	}

	void FScratchStructArray::Reset()
	{
		if (Data != nullptr)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE("[TEDS Sorting] Destroy scratch");

			ScriptStruct->DestroyStruct(Data, Count);
			FMemory::Free(Data);
			Data = nullptr;
		}
		ScriptStruct = nullptr;
		Stride = 0;
		Count = 0;
	}

	void FScratchStructArray::ResetAsync()
	{
		if (Data != nullptr)
		{
			// The moved-from array is left empty, so the task is the only owner and stays safe if the sort node goes away first.
			UE::Tasks::Launch(UE_SOURCE_LOCATION,
				[Discarded = MoveTemp(*this)]() mutable
				{
					Discarded.Reset();
				},
				UE::Tasks::ETaskPriority::BackgroundLow);
		}
	}

	bool FScratchStructArray::IsEmpty() const
	{
		return Count == 0;
	}

	int32 FScratchStructArray::Num() const
	{
		return Count;
	}

	const UScriptStruct* FScratchStructArray::GetScriptStruct() const
	{
		return ScriptStruct;
	}

	void* FScratchStructArray::GetData(int32 Index)
	{
		checkf(Index >= 0 && Index < Count, TEXT("Scratch struct array index %i is out of bounds for an array of %i elements."), Index, Count);
		return Data + (static_cast<SIZE_T>(Index) * Stride);
	}

	const void* FScratchStructArray::GetData(int32 Index) const
	{
		checkf(Index >= 0 && Index < Count, TEXT("Scratch struct array index %i is out of bounds for an array of %i elements."), Index, Count);
		return Data + (static_cast<SIZE_T>(Index) * Stride);
	}

	FStructArrayView FScratchStructArray::GetView()
	{
		return ScriptStruct != nullptr ? FStructArrayView(*ScriptStruct, Data, Count) : FStructArrayView();
	}

	FConstStructArrayView FScratchStructArray::GetConstView() const
	{
		return ScriptStruct != nullptr ? FConstStructArrayView(*ScriptStruct, Data, Count) : FConstStructArrayView();
	}

	void FScratchStructArray::CheckIsExactType(const UScriptStruct* RequestedType) const
	{
		checkf(RequestedType != nullptr, TEXT("Requested type for scratch struct array view can't be null."));
		checkf(ScriptStruct != nullptr, TEXT("Requested type '%s' from a scratch struct array that hasn't been initialized."),
			*RequestedType->GetPathName());
		checkf(ScriptStruct == RequestedType,
			TEXT("Scratch struct array holds '%s' and can't be viewed as '%s'. Derived types are rejected because the view would ")
			TEXT("stride by the wrong element size."),
			*ScriptStruct->GetPathName(), *RequestedType->GetPathName());
	}
} // namespace UE::Editor::DataStorage::QueryStack::Sorting
