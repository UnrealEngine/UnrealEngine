// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.Metrics;
using EpicGames.Perforce;
using HordeServer.VersionControl.Perforce;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Moq;
using OpenTelemetry.Trace;

namespace HordeServer.Tests.Perforce;

/// <summary>
/// Checks that connections created by <see cref="PerforceService"/> are instrumented, so a change to how the service
/// creates connections cannot silently drop the Perforce metrics
/// </summary>
[TestClass]
public sealed class PerforceServiceMetricsTests : IDisposable
{
	readonly Meter _meter = new Meter("PerforceServiceMetricsTests");
	readonly MetricRecorder _recorder;

	public PerforceServiceMetricsTests()
	{
		_recorder = new MetricRecorder(_meter, "horde.perforce.");
	}

	public void Dispose()
	{
		_recorder.Dispose();
		_meter.Dispose();
	}

	sealed class TestPerforceService(Func<IPerforceConnection> createConnection, Meter meter, BuildServerConfig? settings = null)
		: PerforceService(null!, null!, Options.Create(settings ?? new BuildServerConfig()), new TestOptionsMonitor<BuildConfig>(new BuildConfig()), meter, TracerProvider.Default.GetTracer("test"), NullLogger<PerforceService>.Instance)
	{
		protected override Task<IPerforceConnection> CreateConnectionAsync(PerforceSettings settings)
			=> Task.FromResult(createConnection());

		public async Task<IPooledPerforceConnection> CreateTestConnectionAsync(string serverAndPort = "perforce:1666", string baseServerAndPort = "perforce:1666", DateTime? expiresAt = null)
			=> await CreatePooledConnectionAsync(serverAndPort, baseServerAndPort, new Credentials("user", null, "ticket", expiresAt), null, CancellationToken.None);
	}

	static Mock<IPerforceConnection> CreateInnerConnection(string serverAndPort = "perforce:1666")
	{
		Mock<IPerforceSettings> settings = new Mock<IPerforceSettings>();
		settings.SetupGet(x => x.ServerAndPort).Returns(serverAndPort);

		Mock<IPerforceConnection> inner = new Mock<IPerforceConnection>();
		inner.SetupGet(x => x.Settings).Returns(settings.Object);
		inner.Setup(x => x.Command(It.IsAny<string>(), It.IsAny<IReadOnlyList<string>>(), It.IsAny<IReadOnlyList<string>?>(), It.IsAny<byte[]?>(), It.IsAny<string?>(), It.IsAny<bool>()))
			.Returns(() => PerforceOutput.FromData(ReadOnlyMemory<byte>.Empty));
		return inner;
	}

	[TestMethod]
	public async Task PooledConnectionsAreInstrumentedAsync()
	{
		Mock<IPerforceConnection> inner = CreateInnerConnection();
		await using TestPerforceService service = new TestPerforceService(() => inner.Object, _meter);

		using (IPooledPerforceConnection connection = await service.CreateTestConnectionAsync())
		{
#pragma warning disable CA1849 // Command is what the instrumentation wraps; the async helpers call it too
			await using (IPerforceOutput output = connection.Command("changes", Array.Empty<string>(), null, null, null, false))
#pragma warning restore CA1849
			{
				await output.ReadAsync(CancellationToken.None);
			}

			_recorder.RecordObservableInstruments();
			Assert.AreEqual(1.0, _recorder.Get("horde.perforce.connections.in_use").Single().Value);
		}

		IReadOnlyList<RecordedMeasurement> commands = _recorder.Get("horde.perforce.command.duration");
		Assert.AreEqual("success", commands.Single(x => x.GetTag("command") == PerforceMetrics.ConnectCommand).GetTag("outcome"));
		RecordedMeasurement command = commands.Single(x => x.GetTag("command") == "changes");
		Assert.AreEqual("perforce:1666", command.GetTag("server"));

		// Disposing the handle returns the connection to the pool
		_recorder.RecordObservableInstruments();
		Assert.AreEqual(0.0, _recorder.Get("horde.perforce.connections.in_use")[^1].Value);
		Assert.AreEqual(1.0, _recorder.Get("horde.perforce.connections.idle")[^1].Value);
	}

	[TestMethod]
	public async Task ConnectionIsPooledWhenEvictingAnotherThrowsAsync()
	{
		// Returning a connection to a full pool disposes the oldest pooled connection, which throws here
		Mock<IPerforceConnection> pooled = CreateInnerConnection();
		pooled.Setup(x => x.Dispose()).Throws(new InvalidOperationException("Dispose failed"));
		Mock<IPerforceConnection> returned = CreateInnerConnection();
		Queue<IPerforceConnection> connections = new Queue<IPerforceConnection>([pooled.Object, returned.Object]);
		await using (TestPerforceService service = new TestPerforceService(connections.Dequeue, _meter, new BuildServerConfig { PerforceConnectionPoolSize = 1 }))
		{
			using IPooledPerforceConnection first = await service.CreateTestConnectionAsync();
			using IPooledPerforceConnection second = await service.CreateTestConnectionAsync();
			first.Dispose();

			// The error is logged rather than thrown to the caller, which only returned its own connection
			second.Dispose();

			// The returned connection was pooled, so it is no longer counted as in use
			_recorder.RecordObservableInstruments();
			Assert.AreEqual(0.0, _recorder.Get("horde.perforce.connections.in_use").Single().Value);
			Assert.AreEqual(1.0, _recorder.Get("horde.perforce.connections.idle").Single().Value);
			returned.Verify(x => x.Dispose(), Times.Never());
		}

		// The pool owned the returned connection rather than leaking it, so disposing the service closed it. The evicted
		// connection had already left the pool, so it was not disposed again.
		returned.Verify(x => x.Dispose(), Times.Once());
		pooled.Verify(x => x.Dispose(), Times.Once());
	}

	[TestMethod]
	public async Task ExpiredConnectionIsRemovedFromThePoolWhenDisposingItThrowsAsync()
	{
		// A connection returned after its credentials have expired is removed from the pool and disposed, which throws here
		Mock<IPerforceConnection> inner = CreateInnerConnection();
		inner.Setup(x => x.Dispose()).Throws(new InvalidOperationException("Dispose failed"));
		await using (TestPerforceService service = new TestPerforceService(() => inner.Object, _meter))
		{
			// The error is logged rather than thrown to the caller returning the connection
			using (await service.CreateTestConnectionAsync(expiresAt: DateTime.UtcNow - TimeSpan.FromMinutes(1.0)))
			{
			}

			_recorder.RecordObservableInstruments();
			Assert.AreEqual(0, _recorder.Get("horde.perforce.connections.idle").Count);
		}

		// Disposing it again would not succeed, so disposing the service does not try
		inner.Verify(x => x.Dispose(), Times.Once());
	}

	[TestMethod]
	public async Task ReturnedConnectionIsCountedOnceWhileEvictingAnotherAsync()
	{
		// The returned connection is idle as soon as it is added to the pool, before the connection it evicts is disposed. Closing a
		// connection can be slow, so it is disposed without holding the pool lock, which the metrics collection thread takes to count
		// idle connections.
		bool collectedWhileDisposing = false;
		Mock<IPerforceConnection> pooled = CreateInnerConnection();
		pooled.Setup(x => x.Dispose()).Callback(() =>
		{
			Thread collector = new Thread(() => _recorder.RecordObservableInstruments());
			collector.Start();
			collectedWhileDisposing = collector.Join(TimeSpan.FromSeconds(10.0));
		});
		Queue<IPerforceConnection> connections = new Queue<IPerforceConnection>([pooled.Object, CreateInnerConnection().Object]);
		await using TestPerforceService service = new TestPerforceService(connections.Dequeue, _meter, new BuildServerConfig { PerforceConnectionPoolSize = 1 });

		using IPooledPerforceConnection first = await service.CreateTestConnectionAsync();
		using IPooledPerforceConnection second = await service.CreateTestConnectionAsync();
		first.Dispose();
		second.Dispose();

		// The gauges were collected only while the evicted connection was disposed, and counted the returned one as idle only
		Assert.IsTrue(collectedWhileDisposing);
		RecordedMeasurement inUse = _recorder.Get("horde.perforce.connections.in_use").Single();
		RecordedMeasurement idle = _recorder.Get("horde.perforce.connections.idle").Single();
		Assert.AreEqual("perforce:1666", inUse.GetTag("server"));
		Assert.AreEqual(0.0, inUse.Value);
		Assert.AreEqual("perforce:1666", idle.GetTag("server"));
		Assert.AreEqual(1.0, idle.Value);
	}

	[TestMethod]
	public async Task ConnectionsAreTaggedWithTheServerBeforeDnsResolutionAsync()
	{
		// With ResolveDns, the load balancer connects to an address resolved from the configured server
		Mock<IPerforceConnection> inner = CreateInnerConnection("10.1.2.3:1666");
		await using TestPerforceService service = new TestPerforceService(() => inner.Object, _meter);

		using (IPooledPerforceConnection connection = await service.CreateTestConnectionAsync("10.1.2.3:1666", "perforce:1666"))
		{
#pragma warning disable CA1849 // Command is what the instrumentation wraps; the async helpers call it too
			await using (IPerforceOutput output = connection.Command("changes", Array.Empty<string>(), null, null, null, false))
#pragma warning restore CA1849
			{
				await output.ReadAsync(CancellationToken.None);
			}
			_recorder.RecordObservableInstruments();
		}
		_recorder.RecordObservableInstruments();

		// The series do not change as the server's name resolves to other addresses
		Assert.AreEqual(2, _recorder.Get("horde.perforce.command.duration").Count);
		IEnumerable<RecordedMeasurement> measurements = _recorder.Get("horde.perforce.command.duration")
			.Concat(_recorder.Get("horde.perforce.connections.in_use"))
			.Concat(_recorder.Get("horde.perforce.connections.idle"));
		Assert.IsTrue(measurements.All(x => x.GetTag("server") == "perforce:1666"));
	}

	[TestMethod]
	public async Task DisposedServiceIsNoLongerReportedAsync()
	{
		await using TestPerforceService service = new TestPerforceService(() => CreateInnerConnection().Object, _meter);
		using IPooledPerforceConnection connection = await service.CreateTestConnectionAsync();
		await service.DisposeAsync();

		// The connection is still checked out, but the gauges no longer read the disposed service
		_recorder.RecordObservableInstruments();
		Assert.AreEqual(0, _recorder.Get("horde.perforce.connections.in_use").Count);
	}

	[TestMethod]
	public async Task DisposeClosesEveryConnectionWhenOneThrowsAsync()
	{
		Mock<IPerforceConnection> failing = CreateInnerConnection();
		failing.Setup(x => x.Dispose()).Throws(new InvalidOperationException("Dispose failed"));
		Mock<IPerforceConnection> other = CreateInnerConnection();
		Queue<IPerforceConnection> connections = new Queue<IPerforceConnection>([failing.Object, other.Object]);
		await using TestPerforceService service = new TestPerforceService(connections.Dequeue, _meter);
		using IPooledPerforceConnection first = await service.CreateTestConnectionAsync();
		using IPooledPerforceConnection second = await service.CreateTestConnectionAsync();
		first.Dispose();
		second.Dispose();

		// Disposing the first idle connection throws: the error is logged, and the other connection is still closed
		await service.DisposeAsync();
		failing.Verify(x => x.Dispose(), Times.Once());
		other.Verify(x => x.Dispose(), Times.Once());
	}

	[TestMethod]
	public async Task FailureToConnectIsRecordedAsync()
	{
		// The native client connects when the connection is created, and throws if the server cannot be reached
		PerforceException exception = new PerforceException("Connect to server failed; check $P4PORT.");
		await using TestPerforceService service = new TestPerforceService(() => throw exception, _meter);

		Assert.AreSame(exception, await Assert.ThrowsAsync<PerforceException>(() => service.CreateTestConnectionAsync()));

		RecordedMeasurement command = _recorder.Get("horde.perforce.command.duration").Single();
		Assert.AreEqual(PerforceMetrics.ConnectCommand, command.GetTag("command"));
		Assert.AreEqual("perforce:1666", command.GetTag("server"));
		Assert.AreEqual("failure", command.GetTag("outcome"));
		Assert.AreEqual("exception", _recorder.Get("horde.perforce.command.errors").Single().GetTag("error_type"));

		// No connection was checked out of the pool
		_recorder.RecordObservableInstruments();
		Assert.AreEqual(0, _recorder.Get("horde.perforce.connections.in_use").Count);
	}
}
