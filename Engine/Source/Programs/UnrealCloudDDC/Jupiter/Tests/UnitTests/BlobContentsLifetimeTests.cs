// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading.Tasks;
using Jupiter.Common.Implementation;
using Jupiter.Implementation;
using Microsoft.VisualStudio.TestTools.UnitTesting;

// Exercise both disposal APIs, including repeated mixed sync/async calls.
#pragma warning disable CA1849
// Ownership of each test payload transfers to BlobContents and is asserted below.
#pragma warning disable CA2000

namespace Jupiter.Tests.Unit;

[TestClass]
public class BlobContentsLifetimeTests
{
	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task PayloadDisposedOnceWhetherOrNotStreamWasOpenedAsync(bool open, bool asynchronously)
	{
		CountingPayload payload = new CountingPayload();
		BlobContents contents = new BlobContents(payload);
		if (open)
		{
			Assert.IsNotNull(contents.Stream);
		}
		if (asynchronously)
		{
			await contents.DisposeAsync();
		}
		else
		{
			contents.Dispose();
		}
		contents.Dispose();
		await contents.DisposeAsync();
		Assert.AreEqual(1, payload.Disposals);
		Assert.AreEqual(open ? 1 : 0, payload.Stream.Disposals);
		Assert.ThrowsExactly<ObjectDisposedException>(() => contents.Stream.ReadByte());
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task PayloadStillDisposedWhenStreamDisposalFailsAsync(bool asynchronously)
	{
		CountingPayload payload = new CountingPayload();
		payload.Stream.ThrowOnDispose = true;
		BlobContents contents = new BlobContents(payload);
		Assert.IsNotNull(contents.Stream);
		if (asynchronously)
		{
			await Assert.ThrowsExactlyAsync<IOException>(async () => await contents.DisposeAsync());
		}
		else
		{
			Assert.ThrowsExactly<IOException>(contents.Dispose);
		}
		Assert.AreEqual(1, payload.Disposals);
		Assert.AreEqual(1, payload.Stream.Disposals);
		contents.Dispose();
	}

	private sealed class CountingPayload : IBufferedPayload
	{
		public CountingStream Stream { get; } = new CountingStream();
		public int Disposals { get; private set; }
		public long Length => 0;
		public Stream GetStream() => Stream;
		public void Dispose() => Disposals++;
	}

	private sealed class CountingStream : MemoryStream
	{
		public bool ThrowOnDispose { get; set; }
		public int Disposals { get; private set; }
		protected override void Dispose(bool disposing)
		{
			if (disposing)
			{
				Disposals++;
				if (ThrowOnDispose)
				{
					throw new IOException("Stream disposal failed");
				}
			}
			base.Dispose(disposing);
		}
	}
}
