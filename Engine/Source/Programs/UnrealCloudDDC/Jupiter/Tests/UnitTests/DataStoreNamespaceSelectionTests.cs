// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel.DataAnnotations;
using System.Linq;
using System.Threading.Tasks;
using Jupiter.Common;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreNamespaceSelectionTests
{
	[TestMethod]
	[DataRow("*", "fortnite.sddc,fortnite.temp-builds,fortnite.user-builds,ue.user-builds")]
	[DataRow("FORTNITE.*", "fortnite.sddc,fortnite.temp-builds,fortnite.user-builds")]
	[DataRow("*.user-builds", "fortnite.user-builds,ue.user-builds")]
	[DataRow("fort*ddc", "fortnite.sddc")]
	[DataRow("f**nite.*dd*", "fortnite.sddc")]
	[DataRow("*fortnite.sddc*", "fortnite.sddc")]
	public void StarMatchingIsAnchoredAndCaseNormalized(string selector, string expected)
	{
		DataStoreNamespaceSelection selection = new("test", new[] { selector });
		NamespaceId[] result = selection.Resolve(new[] { "fortnite.sddc", "fortnite.temp-builds", "fortnite.user-builds", "ue.user-builds", "*", "jupiter-internal" }, out string[] unmatched);
		Assert.AreEqual(expected, String.Join(",", result));
		Assert.HasCount(0, unmatched);
	}

	[TestMethod]
	public void ExclusionsWinRegardlessOfOrderAndCannotBeReincluded()
	{
		string[] selectors = { "*", "!*.user-builds", "!fortnite.temp-builds", "FORTNITE.USER-BUILDS", "*", "!*.user-builds" };
		string[] policies = { "fortnite.user-builds", "fortnite.temp-builds", "ue.user-builds", "ue.user-builds.archive", "ue.sddc" };
		foreach (IEnumerable<string> order in new[] { selectors, selectors.Reverse() })
		{
			DataStoreNamespaceSelection selection = new("test", order);
			NamespaceId[] result = selection.Resolve(policies, out string[] unmatched);
			Assert.AreEqual("ue.sddc,ue.user-builds.archive", String.Join(",", result));
			Assert.HasCount(0, unmatched);
		}
	}

	[TestMethod]
	public void LiteralsRetainFallbackAndInternalNamespaceCompatibility()
	{
		DataStoreNamespaceSelection selection = new("test", new[] { "*", "SOURCE-ONLY", "jupiter-internal", "source-only" });
		NamespaceId[] result = selection.Resolve(new[] { "*", "jupiter-internal", "named" }, out _);
		Assert.AreEqual("jupiter-internal,named,source-only", String.Join(",", result));
		// Literal-only configurations do not start enumerating policy keys.
		CollectionAssert.AreEqual(new[] { new NamespaceId("source-only") },
			new DataStoreNamespaceSelection("test", new[] { "source-only" }).Resolve(new[] { "invalid/key" }, out _));
	}

	[TestMethod]
	public void WildcardExclusionsDoNotEnumeratePoliciesForLiteralInclusions()
	{
		DataStoreNamespaceSelection selection = new("test", new[] { "MAIN", "main.temp", "!*.temp" });
		Assert.IsFalse(selection.RequiresExpansion);
		CollectionAssert.AreEqual(new[] { new NamespaceId("main") }, selection.Resolve(new[] { "bad/name", "UPPER.CASE" }, out string[] unmatched));
		Assert.HasCount(0, unmatched);
	}

	[TestMethod]
	public void WildcardExclusionsRetainLiteralBudgetValidation()
	{
		ReplicatorSettings settings = new()
		{
			Version = ReplicatorVersion.DataStore,
			NamespacesToReplicate = new() { "first", "second", "removed.temp", "!*.temp" },
			DataStoreTableTypes = new[] { "Ref" }, MaxParallelReplications = 1,
		};
		ValidationResult[] failures = settings.Validate(new ValidationContext(settings)).ToArray();
		Assert.HasCount(1, failures);
		StringAssert.Contains(failures[0].ErrorMessage!, "2 replication jobs", StringComparison.Ordinal);
	}

	[TestMethod]
	[DataRow("UE.DDC", "ue.ddc")]
	[DataRow("ue.Ddc", "ue.ddc")]
	[DataRow("JUPITER-INTERNAL", "jupiter-internal")]
	public void ExpansionRejectsNonCanonicalPolicyKeys(string policy, string canonical)
	{
		DataStoreNamespaceSelection selection = new("case-check", new[] { "*" });
		ArgumentException exception = Assert.ThrowsExactly<ArgumentException>(() => selection.Resolve(new[] { canonical, policy }, out _));
		StringAssert.Contains(exception.Message, "case-check", StringComparison.Ordinal);
		StringAssert.Contains(exception.Message, policy, StringComparison.Ordinal);
		StringAssert.Contains(exception.Message, canonical, StringComparison.Ordinal);
		StringAssert.Contains(exception.Message, "lowercase", StringComparison.Ordinal);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ValidateOnStartRejectsMixedCasePolicyInsteadOfUsingFallbackAsync(bool withFallback)
	{
		Dictionary<string, string?> values = new() { ["Namespaces:Policies:UE.DDC:StoragePool"] = "intended-pool" };
		if (withFallback)
		{
			values.Add("Namespaces:Policies:*:StoragePool", "fallback-pool");
		}
		using ConfigurationManager configuration = new();
		configuration.AddInMemoryCollection(values);
		using IHost host = new HostBuilder().ConfigureServices(services =>
		{
			services.AddOptions<NamespaceSettings>().Bind(configuration.GetSection("Namespaces"));
			services.AddOptions<AuthSettings>().Configure(settings => settings.Enabled = true);
			services.AddSingleton<INamespacePolicyResolver, NamespacePolicyResolver>();
			services.AddOptions<ReplicationSettings>().Configure(settings =>
			{
				settings.Enabled = true;
				settings.Replicators.Add(new()
				{
					Version = ReplicatorVersion.DataStore, ReplicatorName = "case-check",
					NamespacesToReplicate = new() { "*" }, DataStoreTableTypes = new[] { "Cid" }, MaxParallelReplications = 1,
				});
			}).ValidateDataAnnotations().ValidateOnStart();
			services.AddSingleton<IValidateOptions<ReplicationSettings>, DataStoreReplicationSettingsValidator>();
		}).Build();
		NamespaceSettings bound = host.Services.GetRequiredService<IOptionsMonitor<NamespaceSettings>>().CurrentValue;
		Assert.IsTrue(bound.Policies.ContainsKey("UE.DDC"));
		Assert.IsFalse(bound.Policies.ContainsKey("ue.ddc"));
		OptionsValidationException exception = await Assert.ThrowsExactlyAsync<OptionsValidationException>(() => host.StartAsync());
		StringAssert.Contains(exception.Message, "UE.DDC", StringComparison.Ordinal);
		StringAssert.Contains(exception.Message, "ue.ddc", StringComparison.Ordinal);
		StringAssert.Contains(exception.Message, "lowercase", StringComparison.Ordinal);
	}

	[TestMethod]
	public void UnmatchedSelectorsAreReportedOnceWithoutInvalidatingOtherMatches()
	{
		DataStoreNamespaceSelection selection = new("test", new[] { "named", "missing.*", "!absent", "!*.temp-builds", "MISSING.*", "!ABSENT" });
		CollectionAssert.AreEqual(new[] { new NamespaceId("named") }, selection.Resolve(new[] { "*" }, out string[] unmatched));
		CollectionAssert.AreEqual(new[] { "!*.temp-builds", "!absent", "missing.*" }, unmatched);
	}

	[TestMethod]
	[DataRow(null)]
	[DataRow("")]
	[DataRow(" ")]
	[DataRow("!")]
	[DataRow("!!named")]
	[DataRow("na!med")]
	[DataRow("!na!med")]
	[DataRow("name?")]
	[DataRow("[name]")]
	[DataRow("name/path")]
	[DataRow("name\\*")]
	[DataRow("name *")]
	[DataRow("naMé*")]
	[DataRow(".named")]
	[DataRow("named.")]
	public void MalformedSelectorsFailSyntaxValidation(string? selector)
	{
		ReplicatorSettings settings = new() { Version = ReplicatorVersion.DataStore, NamespacesToReplicate = new() { "valid", selector! } };
		Assert.IsTrue(settings.Validate(new ValidationContext(settings)).Any());
	}

	[TestMethod]
	public void InvalidLiteralsAndExclusionOnlyListsFailSyntaxValidation()
	{
		Assert.ThrowsExactly<ArgumentException>(() => new DataStoreNamespaceSelection("test", new[] { new string('a', StringId.MaxLength + 1) }));
		ArgumentException exception = Assert.ThrowsExactly<ArgumentException>(() => new DataStoreNamespaceSelection("test", new[] { "!named", "!other.*" }));
		StringAssert.Contains(exception.Message, "[\"*\", \"!…\"]", StringComparison.Ordinal);
	}

	[TestMethod]
	[DataRow("*", "")]
	[DataRow("*", "*")]
	[DataRow("*", "jupiter-internal")]
	[DataRow("missing.*", "named")]
	public void WildcardsRequireConcreteEligiblePolicies(string selector, string policy)
	{
		Assert.ThrowsExactly<ArgumentException>(() => new DataStoreNamespaceSelection("test", new[] { selector })
			.Resolve(policy.Length == 0 ? Array.Empty<string>() : new[] { policy }, out _));
	}

	[TestMethod]
	[DataRow("")]
	[DataRow("bad/name")]
	[DataRow("name.*")]
	[DataRow(".name")]
	public void ExpansionRejectsMalformedPolicyKeys(string policy)
	{
		Assert.ThrowsExactly<ArgumentException>(() => new DataStoreNamespaceSelection("test", new[] { "*" }).Resolve(new[] { "valid", policy }, out _));
	}

	[TestMethod]
	public void LiteralOrWildcardExclusionsMayNotEmptyTheFinalSelection()
	{
		Assert.ThrowsExactly<ArgumentException>(() => new DataStoreNamespaceSelection("test", new[] { "*", "!*" }).Resolve(new[] { "named" }, out _));
		Assert.ThrowsExactly<ArgumentException>(() => new DataStoreNamespaceSelection("test", new[] { "named", "!named" }).Resolve(Array.Empty<string>(), out _));
	}

	[TestMethod]
	[DataRow("Ref", false, 2)]
	[DataRow("Cid", false, 2)]
	[DataRow("Ref,Cid", false, 4)]
	[DataRow("Ref", true, 2)]
	[DataRow("Cid", true, 1)]
	[DataRow("Ref,Cid", true, 3)]
	public void ResolvedBudgetsUseOnlyIncludedNamespacesAndNormalizedPools(string tables, bool shared, int jobs)
	{
		NamespaceSettings namespaces = new();
		namespaces.Policies.Add("first", new() { StoragePool = "" });
		namespaces.Policies.Add("second", new() { StoragePool = shared ? "DEFAULT" : "second" });
		namespaces.Policies.Add("first.user-builds", new() { StoragePool = "excluded-only" });
		namespaces.Policies.Add("second.temp-builds", new() { StoragePool = "second" });
		IOptionsMonitor<NamespaceSettings> monitor = Mock.Of<IOptionsMonitor<NamespaceSettings>>(options => options.CurrentValue == namespaces);
		NamespacePolicyResolver resolver = new(monitor, Mock.Of<IOptionsMonitor<AuthSettings>>(options => options.CurrentValue == new AuthSettings { Enabled = true }));
		DataStoreReplicationSettingsValidator validator = new(resolver, monitor);
		ReplicatorSettings replicator = new()
		{
			Version = ReplicatorVersion.DataStore, ReplicatorName = "resolved-budget",
			NamespacesToReplicate = new() { "!*.temp-builds", "*", "!*.user-builds" }, DataStoreTableTypes = tables.Split(','),
			MaxParallelReplications = jobs,
		};
		ReplicationSettings settings = new() { Enabled = true, Replicators = new() { replicator } };
		Assert.IsTrue(validator.Validate(null, settings).Succeeded);
		replicator.MaxParallelReplications--;
		Assert.IsTrue(validator.Validate(null, settings).Failed);
		replicator.MaxParallelReplications = -1;
		Assert.AreEqual(Environment.ProcessorCount >= jobs, validator.Validate(null, settings).Succeeded);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ValidateOnStartRejectsEmptyOrUnderBudgetExpansionAsync(bool empty)
	{
		using IHost host = new HostBuilder().ConfigureServices(services =>
		{
			services.AddOptions<NamespaceSettings>().Configure(settings =>
			{
				settings.Policies.Add("first", new());
				settings.Policies.Add("second", new());
			});
			services.AddOptions<ReplicationSettings>().Configure(settings =>
			{
				settings.Enabled = true;
				settings.Replicators.Add(new()
				{
					Version = ReplicatorVersion.DataStore, ReplicatorName = "startup",
					NamespacesToReplicate = empty ? new() { "*", "!*" } : new() { "*" },
					DataStoreTableTypes = new[] { "Ref" }, MaxParallelReplications = 1,
				});
			}).ValidateDataAnnotations().ValidateOnStart();
			services.AddSingleton(Mock.Of<INamespacePolicyResolver>(resolver => resolver.GetPoliciesForNs(It.IsAny<NamespaceId>()) == new NamespacePolicy()));
			services.AddSingleton<IValidateOptions<ReplicationSettings>, DataStoreReplicationSettingsValidator>();
		}).Build();
		OptionsValidationException exception = await Assert.ThrowsExactlyAsync<OptionsValidationException>(() => host.StartAsync());
		StringAssert.Contains(exception.Message, empty ? "empty selection" : "2 replication jobs", StringComparison.Ordinal);
	}
}
