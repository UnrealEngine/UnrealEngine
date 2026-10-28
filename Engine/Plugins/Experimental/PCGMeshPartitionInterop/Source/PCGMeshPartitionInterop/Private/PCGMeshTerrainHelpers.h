// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "UObject/NameTypes.h"

class AActor;
class UTexture;

namespace UE::MeshPartition
{
	class UMeshPartitionDefinition;

	namespace PCGMeshTerrainHelpers
	{
		/** Returns the parent partition's definition for a compiled or editor preview section, or nullptr if unavailable. */
		const UMeshPartitionDefinition* GetMeshPartitionDefinition(AActor* SectionActor);

		/** Returns the section-owned mapping from global channel indices to texture array slices, or nullptr for unsupported actors. */
		const TArray<uint8>* GetChannelTable(AActor* SectionActor);

		/** Returns the baked channel texture array for a compiled or editor preview section, or nullptr if unavailable. */
		UTexture* GetChannelTexture(AActor* SectionActor);

		/** Resolves a global channel name to a section texture array slice. Returns INDEX_NONE for unknown channels and channels absent from this section. */
		int32 ResolveSliceForChannel(FName ChannelName, const TArray<FName>& GlobalChannels, const TArray<uint8>& ChannelTable);

		/** Returns true once the texture has a non-proxy resource, all mips are resident and no initialization or streaming is pending. Null and editor default textures return false. */
		bool IsTextureFullyStreamedIn(UTexture* InTexture);
	}
}
