// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.FunctionalTests.References;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Diagnostics.HealthChecks;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Functional
{
	[TestClass]
	public class LastAccessMemoryReferencesTests : MemoryReferencesTests
	{
		private IServiceProvider _services = null!;

		protected virtual bool? BackgroundServiceSetting => null;

		protected override IEnumerable<KeyValuePair<string, string?>> GetSettings()
		{
			IEnumerable<KeyValuePair<string, string?>> settings = base.GetSettings().Append(
				new KeyValuePair<string, string?>("UnrealCloudDDC:LastAccessRollupFrequencySeconds", "1"));
			if (BackgroundServiceSetting is bool backgroundService)
			{
				settings = settings.Append(new KeyValuePair<string, string?>("UnrealCloudDDC:UseLastAccessBackgroundService", backgroundService.ToString()));
			}
			return settings;
		}

		protected override async Task SeedDbAsync(IServiceProvider provider)
		{
			await base.SeedDbAsync(provider);
			_services = provider;
		}

		[TestMethod]
		public async Task SelectedServiceResolvesItsTrackerAndHealthCheckAsync()
		{
			bool useBackgroundService = BackgroundServiceSetting ?? true;
			Assert.AreEqual(useBackgroundService, _services.GetRequiredService<IOptionsMonitor<UnrealCloudDDCSettings>>().CurrentValue.UseLastAccessBackgroundService);
			ILastAccessServiceStatus background = _services.GetRequiredService<ILastAccessServiceStatus>();
			if (useBackgroundService)
			{
				Assert.AreSame(_services.GetRequiredService<LastAccessBackgroundService>(), background);
				Assert.IsNull(_services.GetService<LastAccessServiceReferences>());
			}
			else
			{
				Assert.AreSame(_services.GetRequiredService<LastAccessServiceReferences>(), background);
				Assert.IsNull(_services.GetService<LastAccessBackgroundService>());
			}
			Assert.AreSame(_services.GetRequiredService<LastAccessTrackerReference>(), _services.GetRequiredService<ILastAccessTracker<LastAccessRecord>>());
			Assert.AreSame(_services.GetRequiredService<LastAccessTrackerReference>(), _services.GetRequiredService<ILastAccessCache<LastAccessRecord>>());
			Assert.AreSame(background, _services.GetServices<IHostedService>().OfType<ILastAccessServiceStatus>().Single());
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			while (!background.Running)
			{
				await Task.Delay(1, timeout.Token);
			}
			LastAccessServiceCheck check = ActivatorUtilities.CreateInstance<LastAccessServiceCheck>(_services);
			HealthCheckResult result = await check.CheckHealthAsync(new HealthCheckContext());
			Assert.AreEqual(HealthStatus.Healthy, result.Status);
		}

		[TestMethod]
		public async Task ReadsPersistObservationTimeAndRespectOptOutAsync()
		{
			BucketId bucket = new BucketId("last-access-test");
			RefId key = RefId.FromName("last-access-observation");
			await ReferencesStore.PutAsync(TestNamespace, bucket, key, new BlobId(new byte[20]), Array.Empty<byte>(), true);
			DateTime old = DateTime.Now.AddDays(-1);
			await ReferencesStore.UpdateLastAccessTimeAsync(TestNamespace, bucket, key, old);
			IRefService refs = _services.GetRequiredService<IRefService>();
			Assert.IsNotNull(await refs.TryGetAsync(TestNamespace, bucket, key, new[] { "name" }, doLastAccessTracking: false));
			Assert.AreEqual(old, await ReferencesStore.GetLastAccessTimeAsync(TestNamespace, bucket, key));
			Assert.AreEqual(0, _services.GetRequiredService<LastAccessTrackerReference>().CachedKeyCount);

			DateTime before = DateTime.UtcNow;
			Assert.IsNotNull(await refs.TryGetAsync(TestNamespace, bucket, key, new[] { "name" }));
			DateTime after = DateTime.UtcNow;
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			DateTime? persisted;
			do
			{
				await Task.Delay(10, timeout.Token);
				persisted = await ReferencesStore.GetLastAccessTimeAsync(TestNamespace, bucket, key);
			} while (persisted == old);

			Assert.IsNotNull(persisted);
			Assert.IsTrue(persisted.Value.ToUniversalTime() >= before);
			Assert.IsTrue(persisted.Value.ToUniversalTime() <= after);
			// Cleanup compares local DateTime values. Keep the existing store boundary compatible outside UTC zones too.
			Assert.AreEqual(DateTimeKind.Local, persisted.Value.Kind);
			Assert.IsTrue(persisted.Value > old);
		}
	}

	[TestClass]
	public class LegacyLastAccessMemoryReferencesTests : LastAccessMemoryReferencesTests
	{
		protected override bool? BackgroundServiceSetting => false;
	}

	[TestClass]
	public class BackgroundLastAccessMemoryReferencesTests : LastAccessMemoryReferencesTests
	{
		protected override bool? BackgroundServiceSetting => true;
	}
}
