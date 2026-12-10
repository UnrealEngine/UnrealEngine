// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel.DataAnnotations;
using System.IO;
using System.Linq;
using System.Text;
using Jupiter.Common;
using Jupiter.DataStore;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class ReplicationSettingsTests
{
	[TestMethod]
	[DataRow(0L)]
	[DataRow(-1L)]
	[DataRow(1L)]
	[DataRow(5000L)]
	[DataRow(9999L)]
	[DataRow(42949672950000L)]
	public void BlobReadIdleTimeoutRejectsInvalidTimerDurations(long ticks)
	{
		ReplicatorSettings settings = new() { Version = ReplicatorVersion.Blobs, NamespaceToReplicate = "test", BlobReadIdleTimeout = TimeSpan.FromTicks(ticks) };
		Assert.ThrowsExactly<ArgumentException>(() => settings.ResolveBlobReadIdleTimeout());
		Assert.IsTrue(settings.Validate(new ValidationContext(settings)).Any());
	}

	[TestMethod]
	public void BlobReadIdleTimeoutAcceptsDefaultDisabledAndBounds()
	{
		ReplicatorSettings settings = new() { Version = ReplicatorVersion.Blobs, NamespaceToReplicate = "test" };
		Assert.AreEqual(TimeSpan.FromMinutes(2), settings.ResolveBlobReadIdleTimeout());
		settings.BlobReadIdleTimeout = null;
		Assert.IsNull(settings.ResolveBlobReadIdleTimeout());
		Assert.IsFalse(settings.Validate(new ValidationContext(settings)).Any());
		settings.BlobReadIdleTimeout = TimeSpan.FromMilliseconds(1);
		Assert.AreEqual(settings.BlobReadIdleTimeout, settings.ResolveBlobReadIdleTimeout());
		settings.BlobReadIdleTimeout = TimeSpan.FromMilliseconds(uint.MaxValue - 1);
		Assert.AreEqual(settings.BlobReadIdleTimeout, settings.ResolveBlobReadIdleTimeout());
	}

	[TestMethod]
	public void ConfigurationCanDisableBlobReadIdleTimeout()
	{
		IConfigurationRoot configuration = new ConfigurationBuilder().AddInMemoryCollection(new Dictionary<string, string?>
		{
			["Version"] = "Blobs", ["NamespaceToReplicate"] = "test", ["BlobReadIdleTimeout"] = null,
		}).Build();
		ReplicatorSettings settings = configuration.Get<ReplicatorSettings>()!;
		Assert.IsNull(settings.ResolveBlobReadIdleTimeout());
	}

	[TestMethod]
	[DataRow("", 120)]
	[DataRow("BlobReadIdleTimeout: \"00:05:00\"", 300)]
	[DataRow("BlobReadIdleTimeout: null", null)]
	public void YamlConfigurationPreservesBlobReadIdleTimeout(string setting, int? seconds)
	{
		using MemoryStream yaml = new(Encoding.UTF8.GetBytes("Version: Blobs\nNamespaceToReplicate: test\n" + setting));
		IConfigurationRoot configuration = new ConfigurationBuilder().AddYamlStream(yaml).Build();
		ReplicatorSettings settings = configuration.Get<ReplicatorSettings>()!;
		Assert.AreEqual(seconds.HasValue ? TimeSpan.FromSeconds(seconds.Value) : (TimeSpan?)null, settings.ResolveBlobReadIdleTimeout());
	}

	[TestMethod]
	public void NamespaceIdentityIgnoresListOrderAndNormalizesDuplicates()
	{
		ReplicatorSettings settings = new() { Version = ReplicatorVersion.DataStore, NamespacesToReplicate = new() { "UE.ddc", "fortnite.sddc", "ue.ddc" } };
		CollectionAssert.AreEqual(new[] { new NamespaceId("fortnite.sddc"), new NamespaceId("ue.ddc") }, settings.ResolveNamespaces());
		ReplicatorSettings singleton = new() { NamespaceToReplicate = "UE.ddc" };
		ReplicatorSettings list = new() { Version = ReplicatorVersion.DataStore, NamespacesToReplicate = new() { "ue.ddc" } };
		CollectionAssert.AreEqual(singleton.ResolveNamespaces(), list.ResolveNamespaces());
	}

	[TestMethod]
	[DataRow("")]
	[DataRow(" ")]
	[DataRow("*")]
	[DataRow("ue.*")]
	[DataRow("ue/ddc")]
	[DataRow("ue?ddc")]
	[DataRow(".ue")]
	public void InvalidNamespaceIsRejectedInEitherForm(string name)
	{
		Assert.ThrowsExactly<ArgumentException>(() => new ReplicatorSettings { NamespaceToReplicate = name }.ResolveNamespaces());
		Assert.ThrowsExactly<ArgumentException>(() => new ReplicatorSettings { Version = ReplicatorVersion.DataStore, NamespacesToReplicate = new() { name } }.ResolveNamespaces());
	}

	[TestMethod]
	public void EmptyAndAmbiguousListsDoNotFallBackToSingular()
	{
		Assert.ThrowsExactly<ArgumentException>(() => new ReplicatorSettings { Version = ReplicatorVersion.DataStore, NamespacesToReplicate = new() }.ResolveNamespaces());
		Assert.ThrowsExactly<ArgumentException>(() => new ReplicatorSettings { Version = ReplicatorVersion.DataStore, NamespaceToReplicate = "ue", NamespacesToReplicate = new() }.ResolveNamespaces());
		Assert.ThrowsExactly<ArgumentException>(() => new ReplicatorSettings { Version = ReplicatorVersion.DataStore, NamespaceToReplicate = "ue", NamespacesToReplicate = new() { "ue" } }.ResolveNamespaces());
	}

	[TestMethod]
	[DataRow(ReplicatorVersion.Blobs)]
	[DataRow(ReplicatorVersion.Refs)]
	public void LegacyReplicatorsRejectLists(ReplicatorVersion version)
	{
		ReplicatorSettings settings = new() { Version = version, NamespacesToReplicate = new() { "ue" } };
		Assert.IsTrue(settings.Validate(new ValidationContext(settings)).Any());
	}

	[TestMethod]
	public void NullReplicatorsReturnValidationFailures()
	{
		ReplicationSettings settings = new() { Enabled = true, Replicators = null! };
		ValidationResult[] results = settings.Validate(new ValidationContext(settings)).ToArray();
		Assert.IsTrue(results.Any(result => result.MemberNames.Contains(nameof(ReplicationSettings.Replicators))));
		DataStoreReplicationSettingsValidator validator = new(Mock.Of<INamespacePolicyResolver>(), Mock.Of<IOptionsMonitor<NamespaceSettings>>());
		Assert.IsTrue(validator.Validate(null, settings).Failed);
		ServiceCollection services = new();
		services.AddOptions<ReplicationSettings>().Configure(options =>
		{
			options.Enabled = true;
			options.Replicators = null!;
		}).ValidateDataAnnotations();
		services.AddSingleton<IValidateOptions<ReplicationSettings>>(validator);
		using ServiceProvider provider = services.BuildServiceProvider();
		OptionsValidationException exception = Assert.ThrowsExactly<OptionsValidationException>(() => provider.GetRequiredService<IOptions<ReplicationSettings>>().Value);
		StringAssert.Contains(exception.Message, nameof(ReplicationSettings.Replicators), StringComparison.Ordinal);
	}

	[TestMethod]
	[DataRow(0, 0)]
	[DataRow(-2, 1)]
	[DataRow(1, 2)]
	[DataRow(3, 4)]
	public void BudgetMustReserveOneWorkerForEveryJob(int budget, int jobs)
	{
		ArgumentException exception = Assert.ThrowsExactly<ArgumentException>(() => new ReplicatorSettings { ReplicatorName = "bounded", MaxParallelReplications = budget }.ResolveDataStoreBudget(jobs));
		StringAssert.Contains(exception.Message, "bounded", StringComparison.Ordinal);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(-1)]
	public void LendingRequiresAPositiveCeiling(int ceiling)
	{
		ReplicatorSettings settings = new() { Version = ReplicatorVersion.DataStore, NamespaceToReplicate = "first", DataStoreMaxParallelReplicationsPerJob = ceiling };
		Assert.ThrowsExactly<ArgumentException>(() => settings.ResolveDataStoreBudget(1));
		Assert.IsTrue(settings.Validate(new ValidationContext(settings)).Any());
	}

	[TestMethod]
	public void LendingDefaultsOffAndRetainsMinimumBudgetValidation()
	{
		ReplicatorSettings settings = new();
		Assert.IsNull(settings.DataStoreMaxParallelReplicationsPerJob);
		settings.DataStoreMaxParallelReplicationsPerJob = 8;
		settings.MaxParallelReplications = 2;
		Assert.AreEqual(2, settings.ResolveDataStoreBudget(2));
		Assert.ThrowsExactly<ArgumentException>(() => settings.ResolveDataStoreBudget(3));
	}

	[TestMethod]
	public void CpuBudgetAndSupportedTableSelectionAreStable()
	{
		Assert.AreEqual(Environment.ProcessorCount, new ReplicatorSettings { MaxParallelReplications = -1 }.ResolveDataStoreBudget(1));
		ReplicatorSettings settings = new() { DataStoreTableTypes = new[] { "Cid", "Ref", "ref", "Blob", "ImportReceipt" } };
		CollectionAssert.AreEquivalent(new[] { TableType.Ref, TableType.Cid }, settings.ResolveDataStoreTables());
		Assert.HasCount(0, new ReplicatorSettings { DataStoreTableTypes = new[] { "Blob" } }.ResolveDataStoreTables());
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public void OptionsValidationRejectsAnEmptyNamespaceList(bool withSingular)
	{
		ServiceCollection services = new();
		services.AddOptions<ReplicationSettings>().Configure(settings =>
		{
			settings.Enabled = true;
			settings.Replicators.Add(new ReplicatorSettings
			{
				Version = ReplicatorVersion.DataStore,
				NamespaceToReplicate = withSingular ? "ue" : "",
				NamespacesToReplicate = new(),
			});
		}).ValidateDataAnnotations();
		using ServiceProvider provider = services.BuildServiceProvider();
		Assert.ThrowsExactly<OptionsValidationException>(() => provider.GetRequiredService<IOptions<ReplicationSettings>>().Value);
	}

	[TestMethod]
	public void SourceSiteConfigurationDoesNotRequireAConnectionString()
	{
		ReplicationSettings settings = new() { Enabled = true };
		settings.Replicators.Add(new() { SourceSite = "source", NamespaceToReplicate = "ue", Version = ReplicatorVersion.DataStore });
		Assert.IsFalse(settings.Validate(new ValidationContext(settings)).Any());
	}

	[TestMethod]
	[DataRow(false, 3, false)]
	[DataRow(false, 4, true)]
	[DataRow(true, 3, true)]
	[DataRow(true, 2, false)]
	public void OptionsValidationUsesDistinctCidPools(bool shared, int budget, bool valid)
	{
		ServiceCollection services = new();
		services.AddOptions<ReplicationSettings>().Configure(settings =>
		{
			settings.Enabled = true;
			settings.Replicators.Add(new ReplicatorSettings
			{
				Version = ReplicatorVersion.DataStore, ReplicatorName = "pool-budget", NamespacesToReplicate = new() { "first", "second" },
				DataStoreTableTypes = new[] { "Ref", "Cid" }, MaxParallelReplications = budget,
			});
		}).ValidateDataAnnotations();
		Mock<INamespacePolicyResolver> policies = new();
		policies.Setup(resolver => resolver.GetPoliciesForNs(new NamespaceId("first"))).Returns(new NamespacePolicy { StoragePool = "first" });
		policies.Setup(resolver => resolver.GetPoliciesForNs(new NamespaceId("second"))).Returns(new NamespacePolicy { StoragePool = shared ? "first" : "second" });
		services.AddSingleton(policies.Object);
		services.AddSingleton<IValidateOptions<ReplicationSettings>, DataStoreReplicationSettingsValidator>();
		using ServiceProvider provider = services.BuildServiceProvider();
		if (valid)
		{
			Assert.HasCount(1, provider.GetRequiredService<IOptions<ReplicationSettings>>().Value.Replicators);
		}
		else
		{
			OptionsValidationException exception = Assert.ThrowsExactly<OptionsValidationException>(() => provider.GetRequiredService<IOptions<ReplicationSettings>>().Value);
			StringAssert.Contains(exception.Message, "pool-budget", StringComparison.Ordinal);
			StringAssert.Contains(exception.Message, "MaxParallelReplications", StringComparison.Ordinal);
		}
	}

	[TestMethod]
	public void ResolvedBudgetValidationLeavesDisabledAndLegacyReplicatorsAlone()
	{
		Mock<INamespacePolicyResolver> policies = new(MockBehavior.Strict);
		DataStoreReplicationSettingsValidator validator = new(policies.Object, Mock.Of<IOptionsMonitor<NamespaceSettings>>());
		ReplicationSettings settings = new() { Replicators = new() { new() { Version = ReplicatorVersion.DataStore, NamespacesToReplicate = new() { "first", "second" }, MaxParallelReplications = 1 } } };
		Assert.IsTrue(validator.Validate(null, settings).Succeeded);
		settings.Enabled = true;
		settings.Replicators.Clear();
		settings.Replicators.Add(new() { Version = ReplicatorVersion.Refs, NamespaceToReplicate = "first" });
		settings.Replicators.Add(new() { Version = ReplicatorVersion.Blobs, NamespaceToReplicate = "second" });
		Assert.IsTrue(validator.Validate(null, settings).Succeeded);
		policies.VerifyNoOtherCalls();
	}

	[TestMethod]
	public void NestedOptionsAndBoundListAreValidated()
	{
		IConfigurationRoot configuration = new ConfigurationBuilder().AddInMemoryCollection(new Dictionary<string, string?>
		{
			["Enabled"] = "true", ["Replicators:0:Version"] = "DataStore", ["Replicators:0:ReplicatorName"] = "bounded",
			["Replicators:0:ConnectionString"] = "http://source", ["Replicators:0:NamespacesToReplicate:0"] = "ue",
			["Replicators:0:NamespacesToReplicate:1"] = "fortnite", ["Replicators:0:MaxParallelReplications"] = "2",
		}).Build();
		ReplicationSettings settings = configuration.Get<ReplicationSettings>()!;
		Assert.HasCount(2, settings.Replicators[0].ResolveNamespaces());
		Assert.IsTrue(settings.Validate(new ValidationContext(settings)).Any());
		settings.Replicators[0].MaxParallelReplications = 3;
		Assert.IsFalse(settings.Validate(new ValidationContext(settings)).Any());
	}
}
