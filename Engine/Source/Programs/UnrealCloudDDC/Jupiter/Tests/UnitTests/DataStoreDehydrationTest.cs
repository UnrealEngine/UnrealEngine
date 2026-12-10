// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using Jupiter.Common;
using Jupiter.DataStore;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.UnitTests
{
	[TestClass]
	public class DataStoreDehydrationTest
	{
		[TestMethod]
		public void RefWithDefaultThresholdIsDehydrated()
		{
			NamespacePolicy policy = new NamespacePolicy { DehydrationIdleThreshold = TimeSpan.FromMinutes(15) };

			bool result = DataStoreTableLogService.ShouldDehydratePartition(TableType.Ref, globalEnabled: true, protectedFromDehydration: false, policy, out TimeSpan idleThreshold);

			Assert.IsTrue(result);
			Assert.AreEqual(TimeSpan.FromMinutes(15), idleThreshold);
		}

		[TestMethod]
		public void RefWithCustomThresholdUsesThatThreshold()
		{
			NamespacePolicy policy = new NamespacePolicy { DehydrationIdleThreshold = TimeSpan.FromMinutes(5) };

			bool result = DataStoreTableLogService.ShouldDehydratePartition(TableType.Ref, globalEnabled: true, protectedFromDehydration: false, policy, out TimeSpan idleThreshold);

			Assert.IsTrue(result);
			Assert.AreEqual(TimeSpan.FromMinutes(5), idleThreshold);
		}

		[TestMethod]
		public void RefWithNullThresholdIsNeverDehydrated()
		{
			NamespacePolicy policy = new NamespacePolicy { DehydrationIdleThreshold = null };

			bool result = DataStoreTableLogService.ShouldDehydratePartition(TableType.Ref, globalEnabled: true, protectedFromDehydration: false, policy, out _);

			Assert.IsFalse(result);
		}

		[TestMethod]
		public void BlobAndCidPartitionsAreNeverDehydrated()
		{
			NamespacePolicy policy = new NamespacePolicy { DehydrationIdleThreshold = TimeSpan.FromMinutes(15) };

			Assert.IsFalse(DataStoreTableLogService.ShouldDehydratePartition(TableType.Blob, globalEnabled: true, protectedFromDehydration: false, policy, out _));
			Assert.IsFalse(DataStoreTableLogService.ShouldDehydratePartition(TableType.Cid, globalEnabled: true, protectedFromDehydration: false, policy, out _));
		}

		[TestMethod]
		public void GlobalSwitchOffDisablesDehydration()
		{
			NamespacePolicy policy = new NamespacePolicy { DehydrationIdleThreshold = TimeSpan.FromMinutes(15) };

			bool result = DataStoreTableLogService.ShouldDehydratePartition(TableType.Ref, globalEnabled: false, protectedFromDehydration: false, policy, out _);

			Assert.IsFalse(result);
		}
	}
}
