// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "DNA3ByteSource.h"
#include "DNA3Image.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/ValueOrError.h"

#include <dna3/Types.h>
#include <n2io/Filter.h>
#include <n2io/Image.h>

class FDNA3MemoryResources;

// The image's private loads, the load gates alone: an image a test streams, or one no import makes.
struct DNA3MODULE_API FDNA3ImageTestSeam
{
	// The module's: a test's allocations take them, and a Load given none, unless it makes resources of its own.
	static const TSharedRef<FDNA3MemoryResources>& GetMemoryResources();

	// The module's: what an asset's load fetches inline.
	static const n2io::ImageFilter& GetInlineUnits();

	// A load's image, null with Result its refusal; Result Ok for an image.
	struct FImageResult
	{
		TSharedPtr<FDNA3Image> Image;
		dna3::Result Result;
	};

	static FImageResult ResultOf(TValueOrError<TSharedRef<FDNA3Image>, dna3::Result>&& Loaded);
	static FImageResult Load(TConstArrayView<uint8> Manifest, TUniquePtr<FDNA3ByteSource>&& Source, const TSharedPtr<FDNA3MemoryResources>& MemoryResources = nullptr);
	static uint32 GetNumUnloadsOnTheGameThread(const FDNA3Image& Image);
	static FDNA3ReadCount GetReadCount(const FDNA3Image& Image);
	// Whether the module's inline filter takes UnitType; a filter by unit type reads no context: asked bare.
	static bool IsInlineUnit(uint32 UnitType);
	static FImageResult LoadWithNoResources(TConstArrayView<uint8> Manifest, TUniquePtr<FDNA3ByteSource>&& Source);
	static FImageResult LoadWithNoResources(TArray<uint8>&& Bytes);
	static FImageResult Load(TArray<uint8>&& Bytes, const TSharedPtr<FDNA3MemoryResources>& MemoryResources = nullptr);
	// The OnFetched of the image's last fetch triggered by the test, as the landing of its reads would: whether one stood.
	static bool TriggerTheLastFetch(FDNA3Image& Image);
};

#endif
