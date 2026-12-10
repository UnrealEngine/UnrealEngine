// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCoreTypes.h"
#include "MassCoreModuleState.h"
#include "HAL/IConsoleManager.h"

namespace UE::Mass
{
	namespace Private
	{
		std::atomic<bool> bModuleDefaultsPublished = false;

		int32 DefaultChunkMemorySize = DefaultChunkMemorySizeFallback;
		FAutoConsoleVariableRef CVarDefaultChunkMemorySize(TEXT("mass.DefaultChunkMemorySize"), DefaultChunkMemorySize
			, TEXT("Chunk memory size (in bytes) used for archetypes created without an explicit chunk memory size. ")
			TEXT("Entity managers cache the value at initialization time (sanitized, non-positive values falling back ")
			TEXT("to the compiled-in default), so changes affect only subsequently created managers."), ECVF_Default);
	} // namespace Private

	uint32 GetDefaultChunkMemorySize()
	{
		return UE::Mass::Private::DefaultChunkMemorySize > 0
			? static_cast<uint32>(UE::Mass::Private::DefaultChunkMemorySize)
			: DefaultChunkMemorySizeFallback;
	}

	void SetDefaultChunkMemorySize(const uint32 InChunkMemorySize)
	{
		// FAutoConsoleVariableRef doesn't expose its IConsoleVariable, so look it up by name - fine here,
		// since this cpp is where that name is registered.
		IConsoleVariable* ConsoleVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("mass.DefaultChunkMemorySize"));
		check(ConsoleVariable);
		ConsoleVariable->Set(static_cast<int32>(InChunkMemorySize), ECVF_SetByProjectSetting);
	}
} // namespace UE::Mass

FString LexToString(const EMassObservedOperationFlags Value)
{
	switch (Value)
	{
	case EMassObservedOperationFlags::None:
		return ("None");
	case EMassObservedOperationFlags::AddElement:
		return ("AddElement");
	case EMassObservedOperationFlags::RemoveElement:
		return ("RemoveElement");
	case EMassObservedOperationFlags::CreateEntity:
		return ("CreateEntity");
	case EMassObservedOperationFlags::DestroyEntity:
		return ("DestroyEntity");
	case EMassObservedOperationFlags::Add:
		return ("AddElement | CreateEntity");
	case EMassObservedOperationFlags::Remove:
		return ("RemoveElement | DestroyEntity");
	case EMassObservedOperationFlags::All:
		return ("Add | Remove");
	default:
		return "UNDEFINED";
	}
}

void FMassGenericPayloadView::SwapElementsToEnd(const int32 StartIndex, int32 NumToMove)
{
	check(StartIndex >= 0 && NumToMove >= 0);

	if (UNLIKELY(NumToMove <= 0 || StartIndex < 0))
	{
		return;
	}

	TArray<uint8, TInlineAllocator<16>> MovedElements;

	for (FStructArrayView& StructArrayView : Content)
	{
		check((StartIndex + NumToMove) <= StructArrayView.Num());
		if (StartIndex + NumToMove >= StructArrayView.Num())
		{
			// nothing to do here, the elements are already at the back
			continue;
		}

		uint8* ViewData = static_cast<uint8*>(StructArrayView.GetData());
		const uint32 ElementSize = StructArrayView.GetTypeSize();
		const uint32 MovedStartOffset = StartIndex * ElementSize;
		const uint32 MovedSize = NumToMove * ElementSize;
		const uint32 MoveOffset = (StructArrayView.Num() - (StartIndex + NumToMove)) * ElementSize;

		MovedElements.Reset();
		MovedElements.Append(ViewData + MovedStartOffset, MovedSize);
		FMemory::Memmove(ViewData + MovedStartOffset, ViewData + MovedStartOffset + MovedSize, MoveOffset);
		FMemory::Memcpy(ViewData + MovedStartOffset + MoveOffset, MovedElements.GetData(), MovedSize);
	}
}
