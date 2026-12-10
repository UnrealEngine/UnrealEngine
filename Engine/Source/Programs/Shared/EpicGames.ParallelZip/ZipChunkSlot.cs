// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading;

namespace EpicGames.ParallelZip;

/// <summary>
/// A recycled buffer and its handshake, through which one block travels from the reader, via a worker, to the writer.
/// </summary>
/// <remarks>
/// Slots are allocated once and reused in a ring, which is what bounds the pipeline's memory and keeps multi-megabyte
/// output buffers out of the allocator. The resources here are deliberately mutable and shared between three threads;
/// the values passed between those threads are the immutable <see cref="ZipChunkJob"/> and <see cref="ZipChunkResult"/>,
/// each published by exactly one thread and read after a semaphore has established the ordering.
/// </remarks>
/// <param name="capacity">Initial size of the compressed output buffer</param>
internal sealed class ZipChunkSlot(int capacity) : IDisposable
{
	/// <summary>
	/// Released by the writer once the slot's data has been written.
	/// </summary>
	public SemaphoreSlim Free { get; } = new(1, 1);

	/// <summary>
	/// Released by a worker once the slot holds compressed data.
	/// </summary>
	public SemaphoreSlim Ready { get; } = new(0, 1);

	/// <summary>
	/// Compressed output. Reused between blocks so the underlying buffer is only grown once.
	/// </summary>
	public MemoryStream Output { get; } = new(capacity);

	/// <summary>
	/// The block to compress. Set by the reader before the slot is queued.
	/// </summary>
	public ZipChunkJob Job { get; set; }

	/// <summary>
	/// What the worker produced. Set before <see cref="Ready"/> is released.
	/// </summary>
	public ZipChunkResult Result { get; set; }

	/// <inheritdoc/>
	public void Dispose()
	{
		Free.Dispose();
		Ready.Dispose();
		Output.Dispose();
	}
}
