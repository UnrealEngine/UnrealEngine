// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Serialization;
using Jupiter.DataStore;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit
{
	[TestClass]
	public class CbObjectStreamTests
	{

		[TestMethod]
		public async Task ReadCBObjectStreamAsync()
		{
			string fileName = "CompactBinaryStreams/09b875b6a33f92f8b441f1bf.bulk";
			FileInfo fi = new FileInfo(fileName);
			await using FileStream fs = fi.OpenRead();
			await using CbObjectStreamReader streamReader = new CbObjectStreamReader(fileName, fs, 65536);

			int countOfObjectsFound = 0;
			await foreach (byte[] b in streamReader.GetObjectBuffersAsync(CancellationToken.None))
			{
				CbArray a = new CbArray(b);

				CbField[] fields = a.ToArray();
				Assert.AreEqual(2, fields.Length);

				Assert.AreNotEqual(CbField.Empty, fields[0]);
				Assert.AreNotEqual(IoHash.Zero, fields[0].AsHash());

				Assert.AreNotEqual(CbField.Empty, fields[1]);
				Assert.AreNotEqual(CbObject.Empty, fields[1].AsObject());

				countOfObjectsFound++;
			}

			Assert.AreEqual(32128, countOfObjectsFound);
		}

		[TestMethod]
		public async Task ReadCBObjectStream2Async()
		{
			string fileName = "CompactBinaryStreams/09b87232a33f92edb441f1bf.bulk";
			FileInfo fi = new FileInfo(fileName);
			await using FileStream fs = fi.OpenRead();
			await using CbObjectStreamReader streamReader = new CbObjectStreamReader(fileName, fs, 65536);

			int countOfObjectsFound = 0;
			await foreach (byte[] b in streamReader.GetObjectBuffersAsync(CancellationToken.None))
			{
				CbArray a = new CbArray(b);

				CbField[] fields = a.ToArray();
				Assert.AreEqual(2, fields.Length);

				Assert.AreNotEqual(CbField.Empty, fields[0]);
				Assert.AreNotEqual(IoHash.Zero, fields[0].AsHash());

				Assert.AreNotEqual(CbField.Empty, fields[1]);
				Assert.AreNotEqual(CbObject.Empty, fields[1].AsObject());

				countOfObjectsFound++;
			}

			Assert.AreEqual(579948, countOfObjectsFound);
		}
	}
}
