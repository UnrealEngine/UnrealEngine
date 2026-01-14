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
	 * IREECpu model data class.
	 */
	class FModelData
	{
	public:
		/**
		 * Loads this model from Data that was produced using the Store method
		 *
		 * @return true if loading was successfull, false otherwise, this leaves the object in an undefined state
		 */
		bool Load(TConstArrayView64<uint8> Data);

		/**
		* Serializes this model into Data
		*
		* @return true if storing was successfull, false otherwise
		*/
		bool Store(TArray64<uint8>& Data);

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

	private:
		void Serialize(FArchive& Ar);
	};
} // UE::NNERuntimeIREE::CPU::Private

/**
 * IREERdg model data header struct.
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
	 * IREERdg model data class.
	 */
	class FModelData
	{
	public:
		/**
		 * Loads this model from Data that was produced using the Store method
		 *
		 * @return true if loading was successfull, false otherwise, this leaves the object in an undefined state
		 */
		bool Load(TConstArrayView64<uint8> Data);

		/**
		* Serializes this model into Data
		*
		* @return true if storing was successfull, false otherwise
		*/
		bool Store(TArray64<uint8>& Data);

		/**
		 * Gets Header without loading entire ModelData and checks for matching Guid and Version
		 */
		static bool ReadHeaderAndIsSameGuidAndVersion(FArchive& Ar, FGuid Guid, int32 Version, FNNERuntimeIREEModelDataHeaderRDG& OutHeader);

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

	private:
		void Serialize(FArchive& Ar);
	};
} // UE::NNERuntimeIREE::RDG::Private
