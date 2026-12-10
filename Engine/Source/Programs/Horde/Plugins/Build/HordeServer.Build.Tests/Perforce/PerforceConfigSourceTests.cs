// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Perforce;
using HordeServer.Users;
using HordeServer.VersionControl.Perforce;
using Microsoft.Extensions.Caching.Memory;
using Microsoft.Extensions.Logging;
using Moq;

namespace HordeServer.Tests.Perforce;

/// <summary>
/// Tests that <see cref="PerforceConfigSource"/> does not strand connections when login fails. The source is
/// polled once a minute, so a connection dropped without being disposed leaks a native client (and its
/// background thread, which roots it against the finalizer) for the lifetime of the process.
/// </summary>
[TestClass]
public class PerforceConfigSourceTests
{
	const string ServerAndPort = "ssl:perforce-test:1666";
	const string UserName = "svc-horde";

	/// <summary>
	/// Logger which records the level of each entry, to check what a failure is reported as
	/// </summary>
	sealed class RecordingLogger : ILogger<PerforceConfigSource>
	{
		public List<LogLevel> Entries { get; } = [];

		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter) => Entries.Add(logLevel);
	}

	/// <summary>
	/// Logger which fails, standing in for a log sink which throws while a failure is being reported
	/// </summary>
	sealed class ThrowingLogger : ILogger<PerforceConfigSource>
	{
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter) => throw new InvalidOperationException("Log sink failure");
	}

	static Mock<IPerforceConnection> CreateConnection(Exception commandException)
	{
		Mock<IPerforceConnection> connection = new Mock<IPerforceConnection>();
		connection.SetupGet(x => x.Settings).Returns(new PerforceSettings(ServerAndPort, UserName));
		connection.Setup(x => x.Command(It.IsAny<string>(), It.IsAny<IReadOnlyList<string>>(), It.IsAny<IReadOnlyList<string>?>(), It.IsAny<byte[]?>(), It.IsAny<string?>(), It.IsAny<bool>()))
			.Throws(() => commandException);
		return connection;
	}

	static PerforceConfigSource CreateConfigSource(IMemoryCache cache, ILogger<PerforceConfigSource> logger)
	{
		return new PerforceConfigSource(new TestOptionsMonitor<BuildServerConfig>(new BuildServerConfig()), Mock.Of<IUserCollection>(), cache, logger);
	}

	static PerforceConnectionSettings CreateConnectionSettings(PerforceCredentials credentials)
	{
		return new PerforceConnectionSettings { Id = new PerforceConnectionId("test"), ServerAndPort = ServerAndPort, Credentials = credentials };
	}

	static void VerifyNoCommands(Mock<IPerforceConnection> connection)
	{
		connection.Verify(x => x.Command(It.IsAny<string>(), It.IsAny<IReadOnlyList<string>>(), It.IsAny<IReadOnlyList<string>?>(), It.IsAny<byte[]?>(), It.IsAny<string?>(), It.IsAny<bool>()), Times.Never());
	}

	[TestMethod]
	public async Task FailedLoginDisposesConnectionAsync()
	{
		// A rotated SSL certificate with no matching 'p4 trust' entry fails the login command
		Mock<IPerforceConnection> connection = CreateConnection(new PerforceException("Perforce password (P4PASSWD) invalid or unset."));
		using MemoryCache cache = new MemoryCache(new MemoryCacheOptions());
		RecordingLogger logger = new RecordingLogger();

		PerforceConfigSource configSource = CreateConfigSource(cache, logger);
		PerforceConnectionSettings connectionSettings = CreateConnectionSettings(new PerforceCredentials { UserName = UserName, Password = "password" });

		// The caller's using statement never binds the connection when this throws, so it has to be disposed here
		await Assert.ThrowsExactlyAsync<PerforceException>(() => configSource.LoginIfRequiredAsync(connection.Object, connectionSettings, CancellationToken.None));
		connection.Verify(x => x.Dispose(), Times.Once());
		CollectionAssert.AreEqual(new[] { LogLevel.Error }, logger.Entries);
	}

	[TestMethod]
	public async Task LogFailureStillDisposesConnectionAsync()
	{
		Mock<IPerforceConnection> connection = CreateConnection(new PerforceException("Perforce password (P4PASSWD) invalid or unset."));
		using MemoryCache cache = new MemoryCache(new MemoryCacheOptions());

		PerforceConfigSource configSource = CreateConfigSource(cache, new ThrowingLogger());
		PerforceConnectionSettings connectionSettings = CreateConnectionSettings(new PerforceCredentials { UserName = UserName, Password = "password" });

		// Reporting the failure throws in place of the login error, but the connection still must not be stranded
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => configSource.LoginIfRequiredAsync(connection.Object, connectionSettings, CancellationToken.None));
		connection.Verify(x => x.Dispose(), Times.Once());
	}

	[TestMethod]
	public async Task CancelledLoginDisposesConnectionAsync()
	{
		Mock<IPerforceConnection> connection = CreateConnection(new OperationCanceledException());
		using MemoryCache cache = new MemoryCache(new MemoryCacheOptions());
		RecordingLogger logger = new RecordingLogger();

		PerforceConfigSource configSource = CreateConfigSource(cache, logger);
		PerforceConnectionSettings connectionSettings = CreateConnectionSettings(new PerforceCredentials { UserName = UserName, Password = "password" });

		// A login cancelled by server shutdown must still be disposed, but is not a login failure
		await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => configSource.LoginIfRequiredAsync(connection.Object, connectionSettings, CancellationToken.None));
		connection.Verify(x => x.Dispose(), Times.Once());
		Assert.AreEqual(0, logger.Entries.Count, "Cancellation should not be logged as a login failure");
	}

	[TestMethod]
	public async Task TicketSkipsLoginAndKeepsConnectionAsync()
	{
		Mock<IPerforceConnection> connection = CreateConnection(new PerforceException("login should not have been attempted"));
		using MemoryCache cache = new MemoryCache(new MemoryCacheOptions());
		RecordingLogger logger = new RecordingLogger();

		PerforceConfigSource configSource = CreateConfigSource(cache, logger);
		PerforceConnectionSettings connectionSettings = CreateConnectionSettings(new PerforceCredentials { UserName = UserName, Ticket = "ticket" });

		// A ticket skips login, so the connection is handed to the caller intact rather than disposed
		IPerforceConnection result = await configSource.LoginIfRequiredAsync(connection.Object, connectionSettings, CancellationToken.None);
		Assert.AreSame(connection.Object, result);
		VerifyNoCommands(connection);
		connection.Verify(x => x.Dispose(), Times.Never());
		Assert.AreEqual(0, logger.Entries.Count);
	}
}
