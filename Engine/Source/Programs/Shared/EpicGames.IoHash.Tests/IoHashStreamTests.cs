// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.IoHash.Tests
{
	[TestClass]
	public class IoHashStreamTests
	{
		static readonly byte[] s_testData = Encoding.ASCII.GetBytes("The quick brown fox jumped over the lazy dog.");

		[TestMethod]
		public async Task HashAndLengthMatchTheDataReadAsync()
		{
			using MemoryStream source = new(s_testData);
			await using Core.IoHashStream stream = new(source);

			using MemoryStream target = new();
			await stream.CopyToAsync(target);

			Assert.AreEqual(s_testData.Length, (int)stream.BytesRead);
			Assert.AreEqual(Core.IoHash.Compute(s_testData), stream.Hash);
			Assert.IsTrue(s_testData.AsSpan().SequenceEqual(target.ToArray()));
		}

		[TestMethod]
		public async Task HashRemainsAvailableAfterDisposalAsync()
		{
			using MemoryStream source = new(s_testData);

			Core.IoHashStream stream = new(source, leaveOpen: true);
			using (MemoryStream target = new())
			{
				await stream.CopyToAsync(target);
			}
			await stream.DisposeAsync();

			// The hash is finalized on the way out, so it describes everything that was read
			Assert.AreEqual(Core.IoHash.Compute(s_testData), stream.Hash);
			Assert.AreEqual(s_testData.Length, (int)stream.BytesRead);
		}

		[TestMethod]
		public async Task HashCoversDataReadAfterQueryingItAsync()
		{
			using MemoryStream source = new(s_testData);
			await using Core.IoHashStream stream = new(source);

			byte[] buffer = new byte[4];
			await stream.ReadExactlyAsync(buffer);
			Assert.AreEqual(Core.IoHash.Compute(buffer), stream.Hash);

			using MemoryStream target = new();
			await stream.CopyToAsync(target);
			Assert.AreEqual(Core.IoHash.Compute(s_testData), stream.Hash);
		}

		[TestMethod]
		public async Task LeaveOpenControlsDisposalOfTheSourceAsync()
		{
			using MemoryStream source = new(s_testData);

			await using (Core.IoHashStream stream = new(source, leaveOpen: true))
			{
				using MemoryStream target = new();
				await stream.CopyToAsync(target);
			}
			Assert.AreEqual(s_testData.Length, (int)source.Position);

			await using (Core.IoHashStream stream = new(source))
			{
			}
			Assert.ThrowsExactly<ObjectDisposedException>(() => source.Position);
		}
	}
}
