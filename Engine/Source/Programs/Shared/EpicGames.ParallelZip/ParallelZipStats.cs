// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.ParallelZip;

/// <summary>
/// Timings and sizes recorded while writing an archive. Intended to be attached to a trace span.
/// </summary>
/// <param name="EntryCount">Number of entries written.</param>
/// <param name="UncompressedSize">Total size of the input files.</param>
/// <param name="CompressedSize">Size of the resulting archive.</param>
/// <param name="WorkerCount">Number of worker threads that were used.</param>
/// <param name="Elapsed">Wall time taken to write the archive.</param>
/// <param name="WriterStallTime">Time the writer spent waiting for compressed data, meaning compression is the bottleneck.</param>
/// <param name="ReaderStallTime">Time the reader spent waiting for a free queue slot, meaning output bandwidth is the bottleneck.</param>
public sealed record ParallelZipStats(
	int EntryCount,
	long UncompressedSize,
	long CompressedSize,
	int WorkerCount,
	TimeSpan Elapsed,
	TimeSpan WriterStallTime,
	TimeSpan ReaderStallTime);
