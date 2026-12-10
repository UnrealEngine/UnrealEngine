// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using HordeServer.Agents;

namespace HordeServer.Tests.Agents
{
	/// <summary>
	/// Tests for <see cref="AutoSdkConfig"/>, in particular the distinction between a disabled config (an empty view)
	/// and one that syncs the whole depot. Conflating the two caused every conform for a pool with no AutoSDK
	/// contributors to sync the entire AutoSDK depot.
	/// </summary>
	[TestClass]
	public class AutoSdkConfigTests
	{
		[TestMethod]
		public void None_IsNotEnabled()
		{
			Assert.IsFalse(AutoSdkConfig.None.IsEnabled);
			Assert.AreEqual(0, AutoSdkConfig.None.View.Count);
		}

		[TestMethod]
		public void Full_IsEnabled()
		{
			Assert.IsTrue(AutoSdkConfig.Full.IsEnabled);
			CollectionAssert.AreEqual(new List<string> { "..." }, AutoSdkConfig.Full.View);
		}

		[TestMethod]
		public void DefaultConstructor_IsNotEnabled()
		{
			Assert.IsFalse(new AutoSdkConfig().IsEnabled);
		}

		/// <summary>
		/// The two constructor overloads are easy to confuse: a null filter means "sync everything", whereas an empty
		/// filter means "disabled".
		/// </summary>
		[TestMethod]
		public void NullFilterSyncsEverything_EmptyFilterIsDisabled()
		{
			AutoSdkConfig nullFilter = new AutoSdkConfig(null);
			CollectionAssert.AreEqual(new List<string> { "..." }, nullFilter.View);
			Assert.IsTrue(nullFilter.IsEnabled);

			AutoSdkConfig emptyFilter = new AutoSdkConfig(Array.Empty<string>());
			Assert.AreEqual(0, emptyFilter.View.Count);
			Assert.IsFalse(emptyFilter.IsEnabled);
		}

		/// <summary>
		/// Merging against None returns a non-null config, so callers must test IsEnabled rather than checking for null.
		/// This is the exact step that let the disabled sentinel through the conform gate.
		/// </summary>
		[TestMethod]
		public void MergeWithNone_IsNonNullButNotEnabled()
		{
			AutoSdkConfig? merged = AutoSdkConfig.Merge(null, AutoSdkConfig.None);
			Assert.IsNotNull(merged);
			Assert.IsFalse(merged.IsEnabled);
		}

		[TestMethod]
		public void MergeNoneWithEnabled_IsEnabled()
		{
			AutoSdkConfig? merged = AutoSdkConfig.Merge(AutoSdkConfig.None, new AutoSdkConfig(new List<string> { "Platform/Sdk/..." }));
			Assert.IsNotNull(merged);
			Assert.IsTrue(merged.IsEnabled);
			CollectionAssert.AreEqual(new List<string> { "Platform/Sdk/..." }, merged.View);
		}

		[TestMethod]
		public void MergeTwoEnabled_ConcatenatesViews()
		{
			AutoSdkConfig? merged = AutoSdkConfig.Merge(
				new AutoSdkConfig(new List<string> { "Platform/Sdk/..." }),
				new AutoSdkConfig(new List<string> { "Platform/OtherSdk/..." }));

			Assert.IsNotNull(merged);
			Assert.IsTrue(merged.IsEnabled);
			Assert.AreEqual(2, merged.View.Count);
			CollectionAssert.Contains(merged.View, "Platform/Sdk/...");
			CollectionAssert.Contains(merged.View, "Platform/OtherSdk/...");
		}

		/// <summary>
		/// A separately constructed empty config must be treated the same as the None singleton. PoolCollection used to
		/// compare against None by reference, which missed this case.
		/// </summary>
		[TestMethod]
		public void SeparatelyConstructedEmptyConfig_MatchesNoneSemantics()
		{
			AutoSdkConfig empty = new AutoSdkConfig(Array.Empty<string>());

			Assert.AreNotSame(AutoSdkConfig.None, empty);
			Assert.AreEqual(AutoSdkConfig.None.IsEnabled, empty.IsEnabled);
			Assert.IsTrue(AutoSdkConfig.Equals(AutoSdkConfig.None, empty));
		}
	}
}
