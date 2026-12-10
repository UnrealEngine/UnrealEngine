// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "LinearModel/LinearModelTypes.h"

#define UE_API TEXTURESYNTHESISCORE_API

namespace UE::TextureSynthesis
{
class IResourceSource;
}

namespace UE::TextureSynthesis::LinearModel
{
/** One NumPy array inside a file buffer. */
struct FNpyArrayView
{
	const uint8* Data = nullptr;
	int64 DataOffset = 0;
	int64 Rows = 0;
	/** shape[1], or 1 for a one-dimensional or flattened array. */
	int64 Columns = 0;
	int32 WordSize = 0;
	/** 'f' float, 'u' unsigned integer. */
	ANSICHAR Kind = 0;
};

/** The file name of a model file, for example "albedo_HF_0.npy". */
UE_API const TCHAR* GetModelFileName(EModelFile File);

/**
 * Parses a version 1.0 NumPy file: little-endian, C order, float32, uint8 or uint16, rank 1 or 2; rank 3 only when
 * bFlattenToColumn is set (the yellow mask).
 */
UE_API bool ParseNpy(TArrayView64<const uint8> Bytes, bool bFlattenToColumn, FNpyArrayView& Out, FString& OutError);

/**
 * Parses ts_params.json and checks its format and version. OutError names the failing member. Every float must be
 * finite and within the float range.
 */
UE_API bool ParseModelParams(const FString& JsonText, FModelParams& Out, FString& OutError);

/** ParseModelParams of the bytes of ts_params.json, decoded as FFileHelper::BufferToString decodes them. */
UE_API bool ParseModelParamsFile(TConstArrayView<uint8> FileBytes, FModelParams& Out, FString& OutError);

/**
 * Where the time of one LoadModelData call went, in milliseconds, so that a regression of the model Init can be told
 * apart: reads, parses, or the wait for whatever did not overlap. The phases on the calling thread add up to TotalMs;
 * the asynchronous reads and the parse tasks overlap them.
 */
struct FModelLoadTimings
{
	/** Reading ts_params.json on the calling thread. */
	double ParamsReadMs = 0.0;
	/** Starting the reads of the NumPy files other than albedo_HF_0.npy, on the calling thread. */
	double StartReadsMs = 0.0;
	/** Reading albedo_HF_0.npy on the calling thread, while the other reads and the parses run. */
	double HFReadMs = 0.0;
	/** From the start of the other NumPy reads to the completion of the last one (asynchronous). */
	double OtherReadsMs = 0.0;
	/** The ts_params.json parse task, from its start to its end. */
	double ParamsParseMs = 0.0;
	/** The NumPy header parses, summed over the files. */
	double NpyParseMs = 0.0;
	/** The calling thread's wait, after its own reads, for the reads and parses still running. */
	double WaitMs = 0.0;
	/** The checks of the shapes, values and parameters after the parses, on the calling thread. */
	double CheckMs = 0.0;
	double TotalMs = 0.0;
};

/**
 * Reads the eight NumPy files and ts_params.json of ModelFolder, checks every shape, type and parameter that the
 * synthesis relies on, rejects float arrays with a value that is not finite, and fills Out. On failure Out is partially
 * filled; callers discard it.
 * The calling thread reads ts_params.json and albedo_HF_0.npy; the parse of ts_params.json runs as a task meanwhile, and
 * the other NumPy files are read with IResourceSource::StartRead (asynchronously where the source can) and parsed as
 * each read completes. No task body blocks. OutTimings, when set, receives the split of the time.
 */
UE_API bool LoadModelData(const IResourceSource& Source, const FString& ModelFolder, FModelData& Out, FString& OutError, FModelLoadTimings* OutTimings = nullptr);
}

#undef UE_API
