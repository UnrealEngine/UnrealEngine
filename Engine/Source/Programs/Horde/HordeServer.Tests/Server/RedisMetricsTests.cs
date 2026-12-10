// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Net;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using HordeServer.Server;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using StackExchange.Redis;

namespace HordeServer.Tests.Server;

[TestClass]
public sealed class RedisMetricsTests : IDisposable
{
	// Handlers attached to and detached from one event of a mocked connection
	sealed class CapturedHandlers<TArgs>
	{
		public List<EventHandler<TArgs>> Added { get; } = new List<EventHandler<TArgs>>();
		public List<EventHandler<TArgs>> Removed { get; } = new List<EventHandler<TArgs>>();

		// Removing any other handler than the one which was attached leaves that one in place. Delegates are compared by
		// equality, as removing a handler from an event does.
		public void AssertDetached()
		{
			Assert.AreEqual(1, Added.Count);
			Assert.AreEqual(1, Removed.Count);
			Assert.AreEqual(Added[0], Removed[0]);
		}
	}

	sealed record ConnectionHandlers(CapturedHandlers<ConnectionFailedEventArgs> Failed, CapturedHandlers<ConnectionFailedEventArgs> Restored, CapturedHandlers<InternalErrorEventArgs> InternalError, CapturedHandlers<RedisErrorEventArgs> ErrorMessage)
	{
		public void AssertDetached()
		{
			Failed.AssertDetached();
			Restored.AssertDetached();
			InternalError.AssertDetached();
			ErrorMessage.AssertDetached();
		}
	}

	readonly Meter _meter = new Meter("RedisMetricsTests");
	readonly MetricRecorder _recorder;
	readonly RedisMetrics _metrics;

	public RedisMetricsTests()
	{
		_recorder = new MetricRecorder(_meter, "horde.redis.");
		_metrics = new RedisMetrics(_meter);
	}

	public void Dispose()
	{
		_metrics.Dispose();
		_recorder.Dispose();
		_meter.Dispose();
	}

	static Mock<IConnectionMultiplexer> CreateConnection(bool isConnected, int outstandingOperations = 0)
	{
		// Commands sent and awaiting a reply are the only outstanding operations the client counts. ConnectionCounters only has
		// internal setters, so they are set by reflection, split over two connection types so that reading only one is caught.
		ServerCounters counters = new ServerCounters(null);
		PropertyInfo awaitingResponse = typeof(ConnectionCounters).GetProperty(nameof(ConnectionCounters.SentItemsAwaitingResponse))!;
		awaitingResponse.SetValue(counters.Interactive, outstandingOperations - (outstandingOperations / 2));
		awaitingResponse.SetValue(counters.Subscription, outstandingOperations / 2);

		Mock<IConnectionMultiplexer> connection = new Mock<IConnectionMultiplexer>();
		connection.SetupGet(x => x.IsConnected).Returns(isConnected);
		connection.Setup(x => x.GetCounters()).Returns(counters);
		return connection;
	}

	// Once an event accessor is set up, Moq no longer attaches the handlers, so Raise does not reach them: tests using this invoke
	// the captured handlers directly
	static ConnectionHandlers CaptureHandlers(Mock<IConnectionMultiplexer> connection)
	{
		ConnectionHandlers handlers = new ConnectionHandlers(new(), new(), new(), new());
		connection.SetupAdd(x => x.ConnectionFailed += It.IsAny<EventHandler<ConnectionFailedEventArgs>>()).Callback<EventHandler<ConnectionFailedEventArgs>>(handlers.Failed.Added.Add);
		connection.SetupRemove(x => x.ConnectionFailed -= It.IsAny<EventHandler<ConnectionFailedEventArgs>>()).Callback<EventHandler<ConnectionFailedEventArgs>>(handlers.Failed.Removed.Add);
		connection.SetupAdd(x => x.ConnectionRestored += It.IsAny<EventHandler<ConnectionFailedEventArgs>>()).Callback<EventHandler<ConnectionFailedEventArgs>>(handlers.Restored.Added.Add);
		connection.SetupRemove(x => x.ConnectionRestored -= It.IsAny<EventHandler<ConnectionFailedEventArgs>>()).Callback<EventHandler<ConnectionFailedEventArgs>>(handlers.Restored.Removed.Add);
		connection.SetupAdd(x => x.InternalError += It.IsAny<EventHandler<InternalErrorEventArgs>>()).Callback<EventHandler<InternalErrorEventArgs>>(handlers.InternalError.Added.Add);
		connection.SetupRemove(x => x.InternalError -= It.IsAny<EventHandler<InternalErrorEventArgs>>()).Callback<EventHandler<InternalErrorEventArgs>>(handlers.InternalError.Removed.Add);
		connection.SetupAdd(x => x.ErrorMessage += It.IsAny<EventHandler<RedisErrorEventArgs>>()).Callback<EventHandler<RedisErrorEventArgs>>(handlers.ErrorMessage.Added.Add);
		connection.SetupRemove(x => x.ErrorMessage -= It.IsAny<EventHandler<RedisErrorEventArgs>>()).Callback<EventHandler<RedisErrorEventArgs>>(handlers.ErrorMessage.Removed.Add);
		return handlers;
	}

	[TestMethod]
	public void ReportsConnectionStates()
	{
		_metrics.AddConnection(CreateConnection(true).Object);
		_metrics.AddConnection(CreateConnection(true).Object);
		_metrics.AddConnection(CreateConnection(false).Object);

		_recorder.RecordObservableInstruments();

		IReadOnlyList<RecordedMeasurement> connections = _recorder.Get("horde.redis.connections");
		Assert.AreEqual(2.0, connections.Single(x => x.GetTag("state") == "connected").Value);
		Assert.AreEqual(1.0, connections.Single(x => x.GetTag("state") == "disconnected").Value);
	}

	[TestMethod]
	public void ReportsOutstandingOperationsOfLiveInstances()
	{
		using RedisMetrics other = new RedisMetrics(_meter);
		_metrics.AddConnection(CreateConnection(true, 2).Object);
		_metrics.AddConnection(CreateConnection(true, 3).Object);
		other.AddConnection(CreateConnection(true, 5).Object);

		_recorder.RecordObservableInstruments();
		Assert.AreEqual(10.0, _recorder.Get("horde.redis.operations.outstanding").Single().Value);

		other.Dispose();
		_recorder.RecordObservableInstruments();

		// The second reading no longer includes the disposed instance
		Assert.AreEqual(5.0, _recorder.Get("horde.redis.operations.outstanding")[^1].Value);
	}

	// The gauges are read on the exporter's thread while the pool's owners create and dispose instances. Without the locks, reading
	// the instance list or the connections of an instance while another thread changes them throws. The number of reads bounds the
	// run. The changes run on their own threads, which have started before the first read and stop after the last, because other
	// tests running in parallel can hold up thread pool work until the reads are done.
	[TestMethod]
	public async Task ReadsGaugesWhileInstancesChangeAsync()
	{
		const int Reads = 20_000;
		using CountdownEvent started = new CountdownEvent(2);
		using CancellationTokenSource stop = new CancellationTokenSource();

		Task StartAddingAndDisposingInstances()
		{
			IConnectionMultiplexer connection = CreateConnection(true, 1).Object;
			return Task.Factory.StartNew(() =>
			{
				started.Signal();
				while (!stop.IsCancellationRequested)
				{
					// Two connections, so that reading the connections can overlap adding one which is not the first
					using RedisMetrics other = new RedisMetrics(_meter);
					other.AddConnection(connection);
					other.AddConnection(connection);
				}
			}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
		}

		Task[] tasks = [StartAddingAndDisposingInstances(), StartAddingAndDisposingInstances()];
		try
		{
			started.Wait();
			for (int idx = 0; idx < Reads; idx++)
			{
				_recorder.RecordObservableInstruments();
			}
		}
		finally
		{
			await stop.CancelAsync();
			await Task.WhenAll(tasks);
		}

		Assert.AreEqual(1, RedisMetrics.GetInstanceCount(_meter));
	}

	// Disposed instances also ignore events which are still in flight, so these tests check the handlers on the
	// connection directly: counting events alone would pass even if the handlers were never detached
	[TestMethod]
	public void DisposeDetachesConnectionEventHandlers()
	{
		Mock<IConnectionMultiplexer> connection1 = CreateConnection(true);
		Mock<IConnectionMultiplexer> connection2 = CreateConnection(true);
		ConnectionHandlers handlers1 = CaptureHandlers(connection1);
		ConnectionHandlers handlers2 = CaptureHandlers(connection2);
		_metrics.AddConnection(connection1.Object);
		_metrics.AddConnection(connection2.Object);
		_metrics.Dispose();

		handlers1.AssertDetached();
		handlers2.AssertDetached();
		Assert.AreEqual(0, _metrics.GetConnections().Length);
	}

	// StackExchange.Redis raises events on the thread pool from a copy of the handlers, so a handler can still run after Dispose
	// has detached it
	[TestMethod]
	public void IgnoresEventsInFlightWhenDisposed()
	{
		Mock<IConnectionMultiplexer> connection = CreateConnection(true);
		ConnectionHandlers handlers = CaptureHandlers(connection);
		_metrics.AddConnection(connection.Object);
		_metrics.Dispose();

		handlers.Failed.Added.Single()(null, new ConnectionFailedEventArgs(null!, null!, ConnectionType.Interactive, ConnectionFailureType.SocketFailure, null!, "test"));
		handlers.Restored.Added.Single()(null, new ConnectionFailedEventArgs(null!, null!, ConnectionType.Interactive, ConnectionFailureType.None, null!, "test"));
		handlers.InternalError.Added.Single()(null, new InternalErrorEventArgs(null!, null!, ConnectionType.Interactive, new InvalidOperationException(), "test"));
		handlers.ErrorMessage.Added.Single()(null, new RedisErrorEventArgs(null!, null!, "ERR test"));

		Assert.AreEqual(0, _recorder.Get("horde.redis.connection.events").Count);
		Assert.AreEqual(0, _recorder.Get("horde.redis.error_replies").Count);
	}

	[TestMethod]
	public void ConnectionAddedAfterDisposeIsIgnored()
	{
		_metrics.Dispose();
		Mock<IConnectionMultiplexer> connection = CreateConnection(true);
		_metrics.AddConnection(connection.Object);

		connection.VerifyAdd(x => x.ConnectionFailed += It.IsAny<EventHandler<ConnectionFailedEventArgs>>(), Times.Never());
		connection.VerifyAdd(x => x.ConnectionRestored += It.IsAny<EventHandler<ConnectionFailedEventArgs>>(), Times.Never());
		connection.VerifyAdd(x => x.InternalError += It.IsAny<EventHandler<InternalErrorEventArgs>>(), Times.Never());
		connection.VerifyAdd(x => x.ErrorMessage += It.IsAny<EventHandler<RedisErrorEventArgs>>(), Times.Never());

		// The disposed instance is no longer reported by the gauges, so check directly that it does not hold the connection
		Assert.AreEqual(0, _metrics.GetConnections().Length);
	}

	[TestMethod]
	public void CountsConnectionEvents()
	{
		Mock<IConnectionMultiplexer> connection = CreateConnection(true);
		_metrics.AddConnection(connection.Object);

		ConnectionFailedEventArgs failedArgs = new ConnectionFailedEventArgs(null!, null!, ConnectionType.Interactive, ConnectionFailureType.SocketFailure, null!, "test");
		connection.Raise(x => x.ConnectionFailed += null, failedArgs);
		connection.Raise(x => x.ConnectionRestored += null, failedArgs);
		connection.Raise(x => x.InternalError += null, new InternalErrorEventArgs(null!, null!, ConnectionType.Subscription, new InvalidOperationException(), "test"));

		IReadOnlyList<RecordedMeasurement> events = _recorder.Get("horde.redis.connection.events");
		Assert.IsTrue(events.All(x => x.Value == 1.0));

		RecordedMeasurement failed = events.Single(x => x.GetTag("event") == "failed");
		Assert.AreEqual("Interactive", failed.GetTag("connection_type"));
		Assert.AreEqual("SocketFailure", failed.GetTag("failure_type"));

		// Internal errors carry no failure type, so they use the type of the ConnectionFailed events which the client raises for the same errors
		RecordedMeasurement internalError = events.Single(x => x.GetTag("event") == "internal_error");
		Assert.AreEqual("Subscription", internalError.GetTag("connection_type"));
		Assert.AreEqual("InternalFailure", internalError.GetTag("failure_type"));
	}

	// The client formats endpoints as host:port, while DnsEndPoint.ToString() prefixes the address family ("Unspecified/host:port")
	[TestMethod]
	public void TagsEventsWithServer()
	{
		Mock<IConnectionMultiplexer> connection = CreateConnection(true);
		_metrics.AddConnection(connection.Object);

		DnsEndPoint dnsEndPoint = new DnsEndPoint("redis.example.com", 6379);
		connection.Raise(x => x.ConnectionFailed += null, new ConnectionFailedEventArgs(null!, dnsEndPoint, ConnectionType.Interactive, ConnectionFailureType.SocketFailure, null!, "test"));
		connection.Raise(x => x.InternalError += null, new InternalErrorEventArgs(null!, new IPEndPoint(IPAddress.Loopback, 6380), ConnectionType.Interactive, new InvalidOperationException(), "test"));
		connection.Raise(x => x.ConnectionRestored += null, new ConnectionFailedEventArgs(null!, null!, ConnectionType.Interactive, ConnectionFailureType.None, null!, "test"));
		connection.Raise(x => x.ErrorMessage += null, new RedisErrorEventArgs(null!, dnsEndPoint, "ERR test"));

		IReadOnlyList<RecordedMeasurement> events = _recorder.Get("horde.redis.connection.events");
		Assert.AreEqual("redis.example.com:6379", events.Single(x => x.GetTag("event") == "failed").GetTag("server"));
		Assert.AreEqual("127.0.0.1:6380", events.Single(x => x.GetTag("event") == "internal_error").GetTag("server"));
		Assert.AreEqual(RedisMetrics.OtherTagValue, events.Single(x => x.GetTag("event") == "restored").GetTag("server"));

		Assert.AreEqual("redis.example.com:6379", _recorder.Get("horde.redis.error_replies").Single(x => x.GetTag("error") == "ERR").GetTag("server"));
	}

	// Error replies to commands (eg. WRONGTYPE, BUSYGROUP) are raised as ErrorMessage while the connection is healthy, so they have
	// their own counter rather than being connection events
	[TestMethod]
	public void CountsErrorRepliesSeparatelyFromConnectionEvents()
	{
		Mock<IConnectionMultiplexer> connection = CreateConnection(true);
		_metrics.AddConnection(connection.Object);

		connection.Raise(x => x.ErrorMessage += null, new RedisErrorEventArgs(null!, null!, "BUSYGROUP Consumer Group name already exists"));

		RecordedMeasurement errorReply = _recorder.Get("horde.redis.error_replies").Single();
		Assert.AreEqual(1.0, errorReply.Value);
		Assert.AreEqual("BUSYGROUP", errorReply.GetTag("error"));
		Assert.AreEqual(0, _recorder.Get("horde.redis.connection.events").Count);
	}

	// The error tag is bounded: anything but a standard Redis error prefix, which is upper case, is tagged as other
	[TestMethod]
	[DataRow("NOSCRIPT", "NOSCRIPT")]
	[DataRow("MYERROR raised by a script", RedisMetrics.OtherTagValue)]
	[DataRow("wrongtype Operation against a key holding the wrong kind of value", RedisMetrics.OtherTagValue)]
	[DataRow(null, RedisMetrics.OtherTagValue)]
	public void TagsErrorRepliesWithStandardPrefix(string? message, string expectedError)
	{
		Mock<IConnectionMultiplexer> connection = CreateConnection(true);
		_metrics.AddConnection(connection.Object);

		connection.Raise(x => x.ErrorMessage += null, new RedisErrorEventArgs(null!, null!, message!));

		Assert.AreEqual(expectedError, _recorder.Get("horde.redis.error_replies").Single().GetTag("error"));
	}

	// RedisService attaches the metrics to each connection its pool creates, and detaches them before it closes the connections. It
	// uses the shared meter by default, which tests running in parallel cannot listen on, so this one passes its own.
	[TestMethod]
	public async Task RedisServiceReportsItsConnectionsUntilDisposedAsync()
	{
		using RedisInstance redisInstance = new RedisInstance();
		await using (RedisService redisService = new RedisService(redisInstance.ConnectionString, redisInstance.DatabaseNumber, NullLogger<RedisService>.Instance, _meter))
		{
			// The pool creates connections on first use
			await redisService.ConnectionPool.GetDatabase().PingAsync();

			_recorder.RecordObservableInstruments();
			Assert.IsGreaterThanOrEqualTo(1.0, _recorder.Get("horde.redis.connections").Single(x => x.GetTag("state") == "connected").Value);
		}

		// The closed connections would be reported as disconnected if they were still tracked
		_recorder.RecordObservableInstruments();
		IReadOnlyList<RecordedMeasurement> connections = _recorder.Get("horde.redis.connections");
		Assert.AreEqual(0.0, connections.Last(x => x.GetTag("state") == "connected").Value);
		Assert.AreEqual(0.0, connections.Last(x => x.GetTag("state") == "disconnected").Value);
	}
}
