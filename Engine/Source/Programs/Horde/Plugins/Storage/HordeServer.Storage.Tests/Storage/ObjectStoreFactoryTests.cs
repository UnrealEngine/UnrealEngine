// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.Metrics;
using System.Text;
using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.ObjectStores;
using HordeServer.Storage;
using HordeServer.Storage.ObjectStores;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;

namespace HordeServer.Tests.Storage;

[TestClass]
public sealed class ObjectStoreFactoryTests : IDisposable
{
	sealed class ServerInfoStub(DirectoryReference dataDir) : IServerInfo
	{
		public SemVer Version => throw new NotImplementedException();
		public string Environment => "test";
		public string SessionId => "test";
		public DirectoryReference AppDir => dataDir;
		public DirectoryReference DataDir => dataDir;
		public IConfiguration Configuration => throw new NotImplementedException();
		public bool ReadOnlyMode => false;
		public bool EnableDebugEndpoints => false;
		public Uri ServerUrl => throw new NotImplementedException();
		public Uri DashboardUrl => throw new NotImplementedException();
		public bool IsRunModeActive(RunMode mode) => true;
	}

	readonly Meter _meter = new Meter("ObjectStoreFactoryTests");
	readonly ServiceProvider _serviceProvider;
	readonly ObjectStoreFactory _factory;

	public ObjectStoreFactoryTests()
	{
		ServiceCollection services = new ServiceCollection();
		services.AddSingleton<FileObjectStoreFactory>();
		_serviceProvider = services.BuildServiceProvider();

		DirectoryReference dataDir = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), nameof(ObjectStoreFactoryTests));
		_factory = new ObjectStoreFactory(_serviceProvider, new ServerInfoStub(dataDir), _meter, NullLogger<ObjectStoreFactory>.Instance);
	}

	public void Dispose()
	{
		_serviceProvider.Dispose();
		_meter.Dispose();
	}

	IObjectStore CreateObjectStore(StorageBackendType type)
	{
#pragma warning disable CA1308 // Backend ids are lower case
		BackendConfig config = new BackendConfig { Id = new BackendId($"test-{type}".ToLowerInvariant()), Type = type };
#pragma warning restore CA1308
		config.Hash = IoHash.Compute(Encoding.UTF8.GetBytes(type.ToString()));
		return _factory.CreateObjectStore(config);
	}

	[TestMethod]
	public void InstrumentsRealBackends()
	{
		Assert.IsInstanceOfType<InstrumentedObjectStore>(CreateObjectStore(StorageBackendType.FileSystem));
	}

	[TestMethod]
	public void DoesNotInstrumentMemoryBackend()
	{
		// Tests cast the in-memory store back to its concrete type, so it must not be wrapped
		Assert.IsInstanceOfType<MemoryObjectStore>(CreateObjectStore(StorageBackendType.Memory));
	}
}
