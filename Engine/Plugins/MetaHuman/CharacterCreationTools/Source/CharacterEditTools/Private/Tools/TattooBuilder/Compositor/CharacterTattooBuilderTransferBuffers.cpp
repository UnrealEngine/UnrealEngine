// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderTransferBuffers.h"

#include "Containers/Map.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "UObject/ObjectKey.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderTransferBuffers"

namespace UE::CharacterEditTools::Tattoo::Private
{
	struct FTransferBuffersCacheEntry
	{
		FString Revision;
		int32 NumCorners = 0;
		TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Buffers;
	};

	static TMap<FObjectKey, FTransferBuffersCacheEntry>& GetTransferBuffersCache()
	{
		static TMap<FObjectKey, FTransferBuffersCacheEntry> Cache;
		return Cache;
	}

	static bool IsValidTransferUV(const FVector2f& InUV)
	{
		constexpr float Min = -1e-6f;
		constexpr float Max = 1.000001f;
		return FMath::IsFinite(InUV.X) && FMath::IsFinite(InUV.Y) && InUV.X >= Min && InUV.X <= Max && InUV.Y >= Min && InUV.Y <= Max;
	}
}

TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> FCharacterTattooBuilderUVTransferBuffers::Create(const FString& InRevision,
	TArray<FVector2f> InSourceUVs, TArray<FVector2f> InTargetUVs, FText* OutError)
{
	using namespace UE::CharacterEditTools::Tattoo::Private;

	auto Fail = [OutError](const FText& InError)
	{
		if (OutError)
		{
			*OutError = InError;
		}
		return TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers>();
	};

	if (InSourceUVs.Num() != InTargetUVs.Num() || InSourceUVs.Num() % 3 != 0)
	{
		return Fail(FText::Format(LOCTEXT("CornerMismatch", "UV transfer needs matching triangle corners ({0} source, {1} target UVs)."),
			InSourceUVs.Num(), InTargetUVs.Num()));
	}
	if (InSourceUVs.IsEmpty())
	{
		return Fail(LOCTEXT("NoCorners", "UV transfer has no triangles."));
	}
	for (int32 Index = 0; Index < InSourceUVs.Num(); ++Index)
	{
		if (!IsValidTransferUV(InSourceUVs[Index]) || !IsValidTransferUV(InTargetUVs[Index]))
		{
			return Fail(FText::Format(LOCTEXT("CornerOutside", "Transfer UVs must be finite and within the unit atlas (corner {0})."), Index));
		}
	}

	TSharedRef<FCharacterTattooBuilderUVTransferBuffers> Buffers = MakeShared<FCharacterTattooBuilderUVTransferBuffers>();
	Buffers->Revision = InRevision;
	Buffers->Corners.SetNumUninitialized(InSourceUVs.Num());
	for (int32 Index = 0; Index < InSourceUVs.Num(); ++Index)
	{
		Buffers->Corners[Index] = FVector4f(InTargetUVs[Index].X, InTargetUVs[Index].Y, InSourceUVs[Index].X, InSourceUVs[Index].Y);
	}
	Buffers->SourceUVs = MoveTemp(InSourceUVs);
	Buffers->TargetUVs = MoveTemp(InTargetUVs);
	return Buffers;
}

TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> FCharacterTattooBuilderUVTransferBuffers::FindOrCreate(
	const UCharacterTattooBuilderSurfaceData* InSurfaceData, FText* OutError)
{
	using namespace UE::CharacterEditTools::Tattoo::Private;
	check(IsInGameThread());

	if (!InSurfaceData)
	{
		if (OutError)
		{
			*OutError = LOCTEXT("NoSurfaceData", "No surface data.");
		}
		return nullptr;
	}

	TMap<FObjectKey, FTransferBuffersCacheEntry>& Cache = GetTransferBuffersCache();
	// Drop entries of destroyed assets so the cache cannot grow without bound.
	for (auto It = Cache.CreateIterator(); It; ++It)
	{
		if (!It.Key().ResolveObjectPtr())
		{
			It.RemoveCurrent();
		}
	}

	const FObjectKey Key(InSurfaceData);
	if (const FTransferBuffersCacheEntry* Entry = Cache.Find(Key))
	{
		if (Entry->Revision == InSurfaceData->Revision && Entry->NumCorners == InSurfaceData->TransferSourceUVs.Num())
		{
			return Entry->Buffers;
		}
	}

	TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Buffers = Create(InSurfaceData->Revision, InSurfaceData->TransferSourceUVs,
		InSurfaceData->TransferTargetUVs, OutError);
	if (Buffers)
	{
		Cache.Add(Key, { InSurfaceData->Revision, InSurfaceData->TransferSourceUVs.Num(), Buffers });
	}
	return Buffers;
}

#undef LOCTEXT_NAMESPACE
