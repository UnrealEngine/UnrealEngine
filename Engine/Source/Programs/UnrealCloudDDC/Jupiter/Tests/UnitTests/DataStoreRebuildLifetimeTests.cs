// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit
{
	[TestClass]
	[DoNotParallelize]
	public class DataStoreRebuildLifetimeTests
	{
		private static DataStoreRebuildService CreateService(IServiceProvider provider, bool enabled = true)
		{
			return new DataStoreRebuildService(provider,
				Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == new DataStoreSettings { Enabled = enabled }),
				Mock.Of<IOptionsMonitor<JupiterSettings>>(m => m.CurrentValue == new JupiterSettings()),
				NullLogger<DataStoreRebuildService>.Instance);
		}

		[TestMethod]
		public async Task StoppingOneServiceRemovesItsGaugesAndLeavesTheOtherReportingAsync()
		{
			Mock<IDataStoreTableService> table = new Mock<IDataStoreTableService>();
			table.Setup(t => t.GetLocalTableTypes()).Returns(new[] { TableType.Ref });
			table.Setup(t => t.GetPendingRebuilds()).Returns(new[] { new PendingRebuild(TableType.Ref, new KeyspaceId("test"), "bucket", 7, DateTime.UtcNow.AddMinutes(-2)) });
			using ServiceProvider provider = new ServiceCollection().AddSingleton(table.Object).BuildServiceProvider();
			using MeterListener listener = new MeterListener();
			List<long> segments = new List<long>();
			List<double> ages = new List<double>();
			listener.InstrumentPublished = (instrument, target) =>
			{
				if (instrument.Meter.Name == DataStoreTelemetry.Name && instrument.Name.StartsWith("datastore.rebuild.", StringComparison.Ordinal))
				{
					target.EnableMeasurementEvents(instrument);
				}
			};
			listener.SetMeasurementEventCallback<long>((instrument, value, tags, state) => segments.Add(value));
			listener.SetMeasurementEventCallback<double>((instrument, value, tags, state) => ages.Add(value));
			listener.Start();
			await using DataStoreRebuildService first = CreateService(provider);
			await using DataStoreRebuildService second = CreateService(provider);
			listener.RecordObservableInstruments();
			CollectionAssert.AreEqual(new long[] { 7, 7 }, segments);
			Assert.AreEqual(2, ages.Count);
			Assert.IsTrue(ages.TrueForAll(age => age >= 120 && age < 180));

			await first.StopAsync(CancellationToken.None);
			segments.Clear();
			ages.Clear();
			listener.RecordObservableInstruments();
			CollectionAssert.AreEqual(new long[] { 7 }, segments);
			Assert.AreEqual(1, ages.Count);

			await second.StopAsync(CancellationToken.None);
			segments.Clear();
			ages.Clear();
			listener.RecordObservableInstruments();
			Assert.AreEqual(0, segments.Count);
			Assert.AreEqual(0, ages.Count);
		}

		[TestMethod]
		[DataRow(true)]
		[DataRow(false)]
		public void DisposedServiceDoesNotKeepItsProviderAlive(bool enabled)
		{
			WeakReference provider = CreateAndDisposeService(enabled);
			GC.Collect();
			GC.WaitForPendingFinalizers();
			GC.Collect();
			Assert.IsFalse(provider.IsAlive, "Observable callbacks must not retain the disposed host's service provider.");
		}

		[MethodImpl(MethodImplOptions.NoInlining)]
		private static WeakReference CreateAndDisposeService(bool enabled)
		{
			using ServiceProvider provider = new ServiceCollection().BuildServiceProvider();
			DataStoreRebuildService service = CreateService(provider, enabled);
			service.DisposeAsync().AsTask().GetAwaiter().GetResult();
			return new WeakReference(provider);
		}
	}
}
