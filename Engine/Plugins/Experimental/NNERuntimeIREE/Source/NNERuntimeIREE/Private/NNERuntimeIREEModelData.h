// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "IREECompilerRDG.h"
#include "NNERuntimeIREECompiler.h"
#include "NNERuntimeIREEMetaData.h"
#include "NNETypes.h"
#include "UObject/Class.h"

#include "NNERuntimeIREEModelData.generated.h"

namespace UE::NNERuntimeIREE::CPU::Private
{
	/**
	 * IREE model data class.
	 */
	class FModelData
	{
	public:
		void Serialize(FArchive& Ar);

		/**
		 * Check data for matching Guid and Version without deserializing everything.
		 */
		static bool IsSameGuidAndVersion(TConstArrayView64<uint8> Data, FGuid Guid, int32 Version);

		/**
		 * A Guid that uniquely identifies this IREE model data.
		 */
		FGuid GUID;

		/**
		 * Current version of this IREE model data.
		 */
		int32 Version;

		/**
		 * A Guid that uniquely identifies the model.
		 */
		FGuid FileId;

		/**
		 * Module meta data.
		 */
		UE::NNERuntimeIREE::FModuleMetaData ModuleMetaData;

		/**
		 * Compiler output.
		 */
		FNNERuntimeIREECompilerResultCPU CompilerResult;
	};
} // UE::NNERuntimeIREE::CPU::Private

/**
 * IREE model data header RDG struct.
 */
USTRUCT()
struct FNNERuntimeIREEModelDataHeaderRDG
{
	GENERATED_BODY()

	/**
	 * A Guid that uniquely identifies this IREE model data.
	 */
	UPROPERTY()
	FGuid GUID;

	/**
	 * Current version of this IREE model data.
	 */
	UPROPERTY()
	int32 Version = 0;

	/**
	 * A Guid that uniquely identifies the model.
	 */
	UPROPERTY()
	FGuid FileId;

	/**
	 * List of shader platforms supported by this IREE model data.
	 */
	UPROPERTY()
	TArray<FString> ShaderPlatforms;
};

namespace UE::NNERuntimeIREE::RDG::Private
{
	/**
	 * IREE model data RDG class.
	 */
	class FModelData
	{
	public:
		void Serialize(FArchive& Ar);

		/**
		 * Check data for matching Guid and Version with only deserializing the header
		 */
		static bool IsSameGuidAndVersion(FArchive& Ar, FGuid Guid, int32 Version);

		static FNNERuntimeIREEModelDataHeaderRDG ReadHeader(FArchive& Ar);

		/**
		 * Model data header.
		 */
		FNNERuntimeIREEModelDataHeaderRDG Header;

		/**
		 * Module meta data.
		 */
		UE::NNERuntimeIREE::FModuleMetaData ModuleMetaData;

		/**
		 * Compiler output.
		 */
		FIREECompilerRDGResult CompilerResult;
	};
} // UE::NNERuntimeIREE::RDG::Private
