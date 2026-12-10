// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Perforce.Managed;
using JobDriver.Utility;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace JobDriver.Tests
{
	using MWO = ManagedWorkspaceOptions;

	[TestClass]
	public class WorkspaceInfoTest
	{
		[TestMethod]
		public void ShouldUseHaveTable()
		{
			Assert.IsTrue(WorkspaceInfo.ShouldUseHaveTable(null));
			Assert.IsTrue(WorkspaceInfo.ShouldUseHaveTable(""));
			Assert.IsTrue(WorkspaceInfo.ShouldUseHaveTable("name=managedWorkspace"));
			Assert.IsTrue(WorkspaceInfo.ShouldUseHaveTable("name=managedWorkspace$#@!@#"));
			Assert.IsTrue(WorkspaceInfo.ShouldUseHaveTable("name=managedWorkspace$#@!@#"));
			Assert.IsTrue(WorkspaceInfo.ShouldUseHaveTable("name=managedWorkspace&useHaveTable=true"));

			Assert.IsFalse(WorkspaceInfo.ShouldUseHaveTable("name=managedWorkspace&useHaveTable=false"));
			Assert.IsFalse(WorkspaceInfo.ShouldUseHaveTable("name=ManagedWorkspace&useHaveTable=FalsE"));
		}

		[TestMethod]
		public void GetManagedWorkspaceOptions()
		{
			ManagedWorkspaceOptions defaultOptions = new();
			Assert.AreEqual(defaultOptions, GetMwOptions(null));
			Assert.AreEqual(defaultOptions, GetMwOptions(""));
			Assert.AreEqual(defaultOptions, GetMwOptions("name=somethingElse&numParallelSyncThreads=111"));
			Assert.AreEqual(new MWO { MinScratchSpace = 444 }, GetMwOptions("name=managedWorkspace&minScratchSpace=444", 10));
			Assert.AreEqual(new MWO { NumParallelSyncThreads = 111 }, GetMwOptions("name=managedWorkspace&numParallelSyncThreads=111"));
			Assert.AreEqual(new MWO { MaxFileConcurrency = 222 }, GetMwOptions("name=managedWorkspace&maxFileConcurrency=222"));
			Assert.AreEqual(new MWO { MaxFileScanConcurrency = 555 }, GetMwOptions("name=managedWorkspace&maxFileScanConcurrency=555"));
			Assert.AreEqual(defaultOptions, GetMwOptions("name=managedWorkspace&maxFileScanConcurrency=notanumber"));
			Assert.AreEqual(new MWO { MaxFileConcurrency = 8, MaxFileScanConcurrency = 16 }, GetMwOptions("name=managedWorkspace&maxFileConcurrency=8&maxFileScanConcurrency=16"));
			Assert.AreEqual(new MWO { MinScratchSpace = 333 }, GetMwOptions("name=managedWorkspace&minScratchSpace=333"));
			Assert.AreEqual(new MWO { UseHaveTable = false }, GetMwOptions("name=managedWorkspace&useHaveTable=false"));
			Assert.AreEqual(new MWO { UseHaveTable = false }, GetMwOptions("name=managedWorkspace&useHaveTable=FalSe"));
			Assert.AreEqual(new MWO { UseHaveTable = true }, GetMwOptions("name=managedWorkspace&useHaveTable=true"));
			Assert.AreEqual(new MWO { UseHaveTable = true }, GetMwOptions("name=managedWorkspace&useHaveTable=TrUE"));
			Assert.AreEqual(new MWO { UseModTime = true }, GetMwOptions("name=managedWorkspace&UseModTime=true"));
		}

		[TestMethod]
		public void GetManagedWorkspaceOptions_MaxCacheSize()
		{
			// Unset -> unbounded (purge disabled), preserving existing behavior
			Assert.AreEqual(MWO.NoCacheSizeLimit, GetMwOptions(null).MaxCacheSize);
			Assert.AreEqual(MWO.NoCacheSizeLimit, GetMwOptions("name=managedWorkspace").MaxCacheSize);

			// Size suffixes (base-1024) and raw bytes
			Assert.AreEqual(200L * 1024 * 1024 * 1024, GetMwOptions("name=managedWorkspace&maxCacheSize=200gb").MaxCacheSize);
			Assert.AreEqual(50L * 1024 * 1024, GetMwOptions("name=managedWorkspace&maxCacheSize=50mb").MaxCacheSize);
			Assert.AreEqual(1048576L, GetMwOptions("name=managedWorkspace&maxCacheSize=1048576").MaxCacheSize);

			// Suffix is case-insensitive
			Assert.AreEqual(2L * 1024 * 1024 * 1024, GetMwOptions("name=managedWorkspace&maxCacheSize=2GB").MaxCacheSize);

			// Zero is valid and means "purge everything"
			Assert.AreEqual(0L, GetMwOptions("name=managedWorkspace&maxCacheSize=0").MaxCacheSize);

			// Invalid value is ignored and left unbounded
			Assert.AreEqual(MWO.NoCacheSizeLimit, GetMwOptions("name=managedWorkspace&maxCacheSize=notanumber").MaxCacheSize);

			// A negative value is rejected and left unbounded (it would otherwise purge the entire cache)
			Assert.AreEqual(MWO.NoCacheSizeLimit, GetMwOptions("name=managedWorkspace&maxCacheSize=-5gb").MaxCacheSize);

			// An overflowing size that saturates to Int64.MaxValue is rejected (it would otherwise collide with the
			// NoCacheSizeLimit sentinel and silently disable purging), as is the sentinel value configured explicitly
			Assert.AreEqual(MWO.NoCacheSizeLimit, GetMwOptions("name=managedWorkspace&maxCacheSize=10000pb").MaxCacheSize);
			Assert.AreEqual(MWO.NoCacheSizeLimit, GetMwOptions($"name=managedWorkspace&maxCacheSize={MWO.NoCacheSizeLimit}").MaxCacheSize);

			// Only honored when the materializer is managedWorkspace
			Assert.AreEqual(MWO.NoCacheSizeLimit, GetMwOptions("name=somethingElse&maxCacheSize=200gb").MaxCacheSize);

			// Composes with the other keys and matches full-record equality
			Assert.AreEqual(new MWO { MaxCacheSize = 200L * 1024 * 1024 * 1024 }, GetMwOptions("name=managedWorkspace&maxCacheSize=200gb"));
		}

		static ManagedWorkspaceOptions GetMwOptions(string? method, long? minScratchSpace = null)
		{
			HordeCommon.Rpc.Messages.RpcAgentWorkspace workspace = new() { Method = method ?? "", MinScratchSpace = minScratchSpace ?? 0 };
			return WorkspaceInfo.GetMwOptions(workspace);
		}
	}
}

