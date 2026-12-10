// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using Jupiter.Common;
using Jupiter.DataStore;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.UnitTests
{
	[TestClass]
	public class DataStoreStartupHydrationTest
	{
		private static readonly KeyspaceId s_namespace = new("my-namespace");

		[TestMethod]
		public void PhaseDefaultsAreSafeBeforeReadyAndWarmEverythingAfterReady()
		{
			SpeculativeHydrationSettings settings = new();

			Assert.AreEqual(SpeculativeHydrationMode.None, settings.PreReady.Mode);
			Assert.AreEqual(SpeculativeHydrationMode.All, settings.PostReady.Mode);
			Assert.AreEqual(new SpeculativeHydrationSelection(false, true), Select(settings, "bucket"));
		}

		[TestMethod]
		public void NoneSelectsNothing()
		{
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.None, SpeculativeHydrationMode.None);
			Assert.AreEqual(default, Select(settings, "bucket"));
		}

		[TestMethod]
		public void AllSelectsEveryRefPrefixInItsPhase()
		{
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.All, SpeculativeHydrationMode.None);
			Assert.AreEqual(new SpeculativeHydrationSelection(true, false), Select(settings, "one"));
			Assert.AreEqual(new SpeculativeHydrationSelection(true, false), Select(settings, "two"));
		}

		[TestMethod]
		public void AllowListSelectsExactNamespaceAndBucket()
		{
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.AllowList, SpeculativeHydrationMode.None,
				new SpeculativeHydrationPartition { Namespace = "my-namespace", Bucket = "selected" });

			Assert.IsTrue(Select(settings, "selected").PreReady);
			Assert.IsFalse(Select(settings, "other").PreReady);
			Assert.IsFalse(DataStoreSpeculativeHydrationService.SelectPhases(TableType.Ref, new KeyspaceId("other-namespace"), "selected", settings).PreReady);
		}

		[TestMethod]
		public void BucketWildcardSelectsEveryBucketInNamespace()
		{
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.AllowList, SpeculativeHydrationMode.None,
				new SpeculativeHydrationPartition { Namespace = "my-namespace", Bucket = "*" });

			Assert.IsTrue(Select(settings, "one").PreReady);
			Assert.IsTrue(Select(settings, "two").PreReady);
			Assert.IsFalse(DataStoreSpeculativeHydrationService.SelectPhases(TableType.Ref, new KeyspaceId("other-namespace"), "one", settings).PreReady);
		}

		[TestMethod]
		public void NamespaceWildcardSelectsBucketAcrossNamespaces()
		{
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.None, SpeculativeHydrationMode.AllowList,
				new SpeculativeHydrationPartition { Namespace = "*", Bucket = "shared" });

			Assert.IsTrue(DataStoreSpeculativeHydrationService.SelectPhases(TableType.Ref, s_namespace, "shared", settings).PostReady);
			Assert.IsTrue(DataStoreSpeculativeHydrationService.SelectPhases(TableType.Ref, new KeyspaceId("other"), "shared", settings).PostReady);
			Assert.IsFalse(Select(settings, "other").PostReady);
		}

		[TestMethod]
		public void DoubleWildcardSelectsEveryRefPrefix()
		{
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.AllowList, SpeculativeHydrationMode.None,
				new SpeculativeHydrationPartition { Namespace = "*", Bucket = "*" });
			Assert.IsTrue(DataStoreSpeculativeHydrationService.SelectPhases(TableType.Ref, new KeyspaceId("anything"), "anything", settings).PreReady);
		}

		[TestMethod]
		public void ExactMatchingIsCaseSensitive()
		{
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.AllowList, SpeculativeHydrationMode.None,
				new SpeculativeHydrationPartition { Namespace = "my-namespace", Bucket = "Bucket" });
			Assert.IsTrue(Select(settings, "Bucket").PreReady);
			Assert.IsFalse(Select(settings, "bucket").PreReady);
		}

		[TestMethod]
		public void GlobalSwitchDisablesBothRefPhases()
		{
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.All, SpeculativeHydrationMode.All);
			settings.Enabled = false;
			Assert.AreEqual(default, Select(settings, "bucket"));
		}

		[TestMethod]
		public void DisabledSettingsDoNotRequireValidPhaseConfiguration()
		{
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.AllowList, SpeculativeHydrationMode.None);
			settings.Enabled = false;
			Assert.IsTrue(settings.IsValid());
		}

		[TestMethod]
		public void DuplicateAllowListEntriesAreInvalid()
		{
			SpeculativeHydrationPartition selector = new() { Namespace = "namespace", Bucket = "bucket" };
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.AllowList, SpeculativeHydrationMode.None, selector, selector);
			Assert.IsFalse(settings.IsValid());
		}

		[TestMethod]
		public void EmptyAllowListSelectorIsInvalid()
		{
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.AllowList, SpeculativeHydrationMode.None,
				new SpeculativeHydrationPartition { Namespace = "namespace", Bucket = "" });
			Assert.IsFalse(settings.IsValid());
		}

		[TestMethod]
		public void AllowListModeRequiresAnEntry()
		{
			Assert.IsFalse(Settings(SpeculativeHydrationMode.AllowList, SpeculativeHydrationMode.None).IsValid());
		}

		[TestMethod]
		public void ConcurrencyAboveMaximumIsInvalid()
		{
			SpeculativeHydrationSettings settings = Settings(SpeculativeHydrationMode.All, SpeculativeHydrationMode.None);
			settings.PreReady.MaxConcurrency = SpeculativeHydrationPhaseSettings.MaximumConcurrency + 1;
			Assert.IsFalse(settings.IsValid());
		}

		[TestMethod]
		public void BlobAndCidRemainPreReadyRegardlessOfRefSwitch()
		{
			SpeculativeHydrationSettings settings = new() { Enabled = false };
			Assert.AreEqual(new SpeculativeHydrationSelection(true, false), DataStoreSpeculativeHydrationService.SelectPhases(TableType.Blob, new KeyspaceId("pool"), "ab", settings));
			Assert.AreEqual(new SpeculativeHydrationSelection(true, false), DataStoreSpeculativeHydrationService.SelectPhases(TableType.Cid, new KeyspaceId("pool"), "cd", settings));
		}

		[TestMethod]
		public void SpeculativelySelectedPartitionIsNotDehydrated()
		{
			NamespacePolicy policy = new() { DehydrationIdleThreshold = TimeSpan.FromMinutes(15) };
			Assert.IsFalse(DataStoreTableLogService.ShouldDehydratePartition(TableType.Ref, globalEnabled: true, protectedFromDehydration: true, policy, out _));
		}

		[TestMethod]
		public void UnselectedPartitionCanBeDehydrated()
		{
			NamespacePolicy policy = new() { DehydrationIdleThreshold = TimeSpan.FromMinutes(15) };
			Assert.IsTrue(DataStoreTableLogService.ShouldDehydratePartition(TableType.Ref, globalEnabled: true, protectedFromDehydration: false, policy, out TimeSpan threshold));
			Assert.AreEqual(TimeSpan.FromMinutes(15), threshold);
		}

		[TestMethod]
		public void ExplicitNeverDehydrateStillWins()
		{
			NamespacePolicy policy = new() { DehydrationIdleThreshold = TimeSpan.Zero };
			Assert.IsFalse(DataStoreTableLogService.ShouldDehydratePartition(TableType.Ref, globalEnabled: true, protectedFromDehydration: false, policy, out _));
		}

		private static SpeculativeHydrationSelection Select(SpeculativeHydrationSettings settings, string bucket) =>
			DataStoreSpeculativeHydrationService.SelectPhases(TableType.Ref, s_namespace, bucket, settings);

		private static SpeculativeHydrationSettings Settings(SpeculativeHydrationMode preReady, SpeculativeHydrationMode postReady, params SpeculativeHydrationPartition[] allowList)
		{
			SpeculativeHydrationSettings settings = new()
			{
				PreReady = new SpeculativeHydrationPhaseSettings { Mode = preReady },
				PostReady = new SpeculativeHydrationPhaseSettings { Mode = postReady },
			};
			settings.PreReady.AllowList.AddRange(allowList);
			settings.PostReady.AllowList.AddRange(allowList);
			return settings;
		}
	}
}
