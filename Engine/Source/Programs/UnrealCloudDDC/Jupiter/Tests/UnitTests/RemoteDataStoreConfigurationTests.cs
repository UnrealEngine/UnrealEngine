// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class RemoteDataStoreConfigurationTests
{
	public static IEnumerable<object[]> ScanConfigurations()
	{
		foreach (string backend in new[] { "DataStore", "Galileo", "Scylla" })
		{
			foreach (string remote in new[] { "Ref", "Blob" })
			{
				foreach (string setting in new[] { "GC:CleanOldRefRecords", "GC:CleanOldBlobs", "ConsistencyCheck:EnableRefStoreChecks", "ConsistencyCheck:EnableBlobStoreChecks", "Metrics:Enabled" })
				{
					yield return new object[] { backend, remote, setting, true };
					yield return new object[] { backend, remote, setting, false };
				}
			}
		}
	}

	[TestMethod]
	[DynamicData(nameof(ScanConfigurations))]
	public async Task ScanValidationDependsOnTheRefBackendAsync(string backend, string remote, string setting, bool enabled)
	{
		Dictionary<string, string?> settings = new Dictionary<string, string?>
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = backend,
			["DataStore:RemoteTables:0"] = remote,
			["DataStore:Enabled"] = enabled.ToString(),
			[setting] = "true",
			["GC:BlobCleanupServiceEnabled"] = "true",
		};
		await using ServiceProvider provider = CreateProvider(settings);
		IStartupValidator validator = provider.GetRequiredService<IStartupValidator>();
		if (enabled && backend == "DataStore" && remote == "Ref")
		{
			OptionsValidationException exception = Assert.ThrowsExactly<OptionsValidationException>(validator.Validate);
			StringAssert.Contains(exception.Message, setting.Replace(':', '.'), StringComparison.Ordinal);
		}
		else
		{
			validator.Validate();
		}
	}

	[TestMethod]
	[DataRow("Ref")]
	[DataRow("Blob")]
	[DataRow("Cid")]
	public async Task DisabledDataStoreIgnoresRemoteSelectionAsync(string table)
	{
		await using ServiceProvider provider = CreateProvider(new Dictionary<string, string?>
		{
			["DataStore:Enabled"] = "false", ["DataStore:RemoteTables:0"] = table,
			["DataStore:RemoteEndpoint"] = null, ["DataStore:RefMergeWritesEnabled"] = "false",
		});
		provider.GetRequiredService<IStartupValidator>().Validate();
		Assert.AreEqual(Enum.Parse<TableType>(table), provider.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.RemoteTables[0]);
	}

	[TestMethod]
	public async Task LocalDefaultsDoNotRequireDataStoreAsync()
	{
		await using ServiceProvider provider = CreateProvider(new Dictionary<string, string?> { ["DataStore:Enabled"] = "false" });
		provider.GetRequiredService<IStartupValidator>().Validate();
		Assert.HasCount(0, provider.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.RemoteTables);
	}

	[TestMethod]
	[DataRow(false, true)]
	[DataRow(true, false)]
	public async Task DisabledOrphanCleanupDoesNotRequireRefScansAsync(bool serviceEnabled, bool cleanupEnabled)
	{
		await using ServiceProvider provider = CreateProvider(new Dictionary<string, string?>
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "DataStore", ["DataStore:RemoteTables:0"] = "Ref",
			["GC:BlobCleanupServiceEnabled"] = serviceEnabled.ToString(), ["GC:CleanOldBlobs"] = cleanupEnabled.ToString(),
		});
		provider.GetRequiredService<IStartupValidator>().Validate();
	}

	private static ServiceProvider CreateProvider(Dictionary<string, string?> overrides)
	{
		Dictionary<string, string?> settings = new Dictionary<string, string?>
		{
			["DataStore:Enabled"] = "true", ["DataStore:RemoteEndpoint"] = "http://datastore/", ["DataStore:RefMergeWritesEnabled"] = "true",
			["GC:CleanOldBlobs"] = "false", ["GC:BlobCleanupServiceEnabled"] = "false",
		};
		IConfiguration configuration = new ConfigurationBuilder().AddInMemoryCollection(settings).AddInMemoryCollection(overrides).Build();
		ServiceCollection services = new ServiceCollection();
		services.AddLogging();
		// BaseStartup normally registers this; the replication settings validator depends on it.
		services.AddSingleton(Mock.Of<INamespacePolicyResolver>());
		new SettingsStartup(configuration).ConfigureSettings(services);
		return services.BuildServiceProvider();
	}

	private sealed class SettingsStartup : JupiterStartup
	{
		public SettingsStartup(IConfiguration configuration) : base(configuration) { }
		public void ConfigureSettings(IServiceCollection services) => OnAddService(services);
	}
}
