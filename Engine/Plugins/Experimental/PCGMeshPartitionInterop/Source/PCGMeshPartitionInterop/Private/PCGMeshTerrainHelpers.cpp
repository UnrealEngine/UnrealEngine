// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGMeshTerrainHelpers.h"

#include "MeshPartition.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionDefinition.h"
#include "Engine/Texture.h"
#include "GameFramework/Actor.h"
#include "TextureResource.h"
#include "Templates/Casts.h"

#if WITH_EDITOR
#include "MeshPartitionPreviewSection.h"
#endif

namespace UE::MeshPartition::PCGMeshTerrainHelpers
{
	// Sentinel used in ChannelTable for "channel not present in this section".
	// Mirrors the "-1" written by MeshPartition (see MeshPartitionChannelCollection.cpp); cast to uint8 = 0xFF.
	constexpr uint8 AbsentChannelSentinel = 0xFF;

	const UMeshPartitionDefinition* GetMeshPartitionDefinition(AActor* SectionActor)
	{
		if (ACompiledSection* Compiled = Cast<ACompiledSection>(SectionActor))
		{
			if (AMeshPartition* Parent = Compiled->GetParentMegaMesh())
			{
				return Parent->GetMeshPartitionDefinition();
			}
		}
#if WITH_EDITOR
		if (APreviewSection* Preview = Cast<APreviewSection>(SectionActor))
		{
			if (AMeshPartition* Parent = Preview->GetParent())
			{
				return Parent->GetMeshPartitionDefinition();
			}
		}
#endif
		return nullptr;
	}

	const TArray<uint8>* GetChannelTable(AActor* SectionActor)
	{
		if (ACompiledSection* Compiled = Cast<ACompiledSection>(SectionActor))
		{
			return &Compiled->GetChannelTable();
		}
#if WITH_EDITOR
		if (APreviewSection* Preview = Cast<APreviewSection>(SectionActor))
		{
			return &Preview->GetChannelTable();
		}
#endif
		return nullptr;
	}

	UTexture* GetChannelTexture(AActor* SectionActor)
	{
		if (ACompiledSection* Compiled = Cast<ACompiledSection>(SectionActor))
		{
			return Compiled->GetChannelTexture();
		}
#if WITH_EDITOR
		if (APreviewSection* Preview = Cast<APreviewSection>(SectionActor))
		{
			return Preview->GetChannelTexture();
		}
#endif
		return nullptr;
	}

	int32 ResolveSliceForChannel(FName ChannelName, const TArray<FName>& GlobalChannels, const TArray<uint8>& ChannelTable)
	{
		const int32 GlobalIndex = GlobalChannels.IndexOfByKey(ChannelName);
		if (GlobalIndex == INDEX_NONE || !ChannelTable.IsValidIndex(GlobalIndex))
		{
			return INDEX_NONE;
		}

		const uint8 Slice = ChannelTable[GlobalIndex];
		return Slice == AbsentChannelSentinel ? INDEX_NONE : static_cast<int32>(Slice);
	}

	bool IsTextureFullyStreamedIn(UTexture* InTexture)
	{
		const FTextureResource* Resource = InTexture ? InTexture->GetResource() : nullptr;

		return InTexture
#if WITH_EDITOR
			&& !InTexture->IsDefaultTexture()
#endif
			&& Resource
			&& !Resource->IsProxy()
			&& !InTexture->HasPendingInitOrStreaming()
			&& InTexture->IsFullyStreamedIn();
	}
}
