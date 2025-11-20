// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CookMetadata.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "IO/IoChunkId.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

namespace UE::IoStore::Private
{

struct FContainerTargetSpec;
struct FIoStoreArguments;
struct FShaderInfo;

// Carries association between shaders and packages from shader processing to size assignment.
struct FShaderAssociationInfo
{
	struct FShaderChunkInfo
	{
		enum EType
		{
			// This shader is referenced by one or more packages and can assign its size to
			// those packages
			Package,
			// This shader is needed by the baseline engine in some manner and is a flat
			// size cost.
			Global,
			// This shader isn't global or referenced by packages - theoretically shouldn't
			// exist.
			Orphan
		};

		EType Type;
		TArray<FName> ReferencedByPackages;
		uint32 CompressedSize = 0;
		UE::Cook::EPluginSizeTypes SizeType;

		// If we are shared across plugins, this is our pseudo plugin name. This is generated during size assignment.
		FString SharedPluginName;
	};

	struct FShaderChunkInfoKey
	{
		FName PakChunkName;
		FIoChunkId IoChunkId;

		friend uint32 GetTypeHash(const FShaderChunkInfoKey& Key)
		{
			return GetTypeHash(Key.IoChunkId);
		}
		friend bool operator == (const FShaderChunkInfoKey& LHS, const FShaderChunkInfoKey& RHS)
		{
			return LHS.PakChunkName == RHS.PakChunkName && LHS.IoChunkId == RHS.IoChunkId;
		}
	};

	TMap<FShaderChunkInfoKey, FShaderChunkInfo> ShaderChunkInfos;

	// The list of shaders referenced by each package. This can be used to look up in to ContainerShaderInfos.
	TMap<FName /* PackageName */, TArray<FShaderChunkInfoKey>> PackageShaderMap;
};

struct FIoStoreShaderLibraryOutput
{
	TArray<FShaderInfo*> ShaderInfos;
	FShaderAssociationInfo AssocInfo;
};

// Processor to load cooked shader libraries and package them into IoStore entries
class FIoStoreShaderLibraryProcessor
{
public:
	void ProcessShaderLibraries(const FIoStoreArguments& Arguments, TArray<FContainerTargetSpec*>& ContainerTargets, FIoStoreShaderLibraryOutput& Output);

};

} // namespace UE::IoStore::Private
