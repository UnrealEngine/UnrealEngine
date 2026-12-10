// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Core;
using EpicGames.Horde;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Implements a mechanism for creating scoped HordeClient instances, and modifying configuration settings
	/// </summary>
	class HordeClientProvider : IHordeClientProvider, IAsyncDisposable
	{
		class HordeClientLifetime : IAsyncDisposable
		{
			readonly TaskCompletionSource _refZeroTcs = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			int _refCount;
			[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2213", Justification = "DisposeAsync awaits all client references before asynchronously disposing this provider.")]
			ServiceProvider _serviceProvider;
			IHordeClient _hordeClient;

			public IHordeClient Client => _hordeClient;

			// The provider holds the first reference.
			public bool HasClientRefs => Volatile.Read(ref _refCount) > 1;

			public HordeClientLifetime(ILoggerFactory loggerFactory, Uri? serverUrl, Func<IServiceProvider, IHordeClient>? createClient)
			{
				_refCount = 1;

				ServiceCollection serviceCollection = new ServiceCollection();
				serviceCollection.AddHorde(options =>
				{
					options.AllowAuthPrompt = false;
					options.ServerUrl = serverUrl;
				});
				if (createClient != null)
				{
					serviceCollection.AddSingleton<IHordeClient>(createClient);
				}
				serviceCollection.AddSingleton<ILoggerFactory>(loggerFactory);
				serviceCollection.AddSingleton(typeof(ILogger<>), typeof(Logger<>));
				_serviceProvider = serviceCollection.BuildServiceProvider();

				_hordeClient = _serviceProvider.GetRequiredService<IHordeClient>();
			}

			public async ValueTask DisposeAsync()
			{
				if (_serviceProvider != null)
				{
					Release();
					await _refZeroTcs.Task.ConfigureAwait(false);

					await Task.Run(() => _serviceProvider.DisposeAsync().AsTask()).ConfigureAwait(false);
					_serviceProvider = null!;
					_hordeClient = null!;
				}
			}

			public void AddRef()
			{
				int refCount = Interlocked.Increment(ref _refCount);
				Debug.Assert(refCount > 1);
			}

			public void Release()
			{
				if (Interlocked.Decrement(ref _refCount) == 0)
				{
					_refZeroTcs.SetResult();
				}
			}
		}

		class HordeClientRef : IHordeClientRef
		{
			HordeClientLifetime? _lifetime;

			public IHordeClient Client
				=> _lifetime?.Client ?? throw new ObjectDisposedException(null);

			public HordeClientRef(HordeClientLifetime lifetime)
			{
				_lifetime = lifetime;
				_lifetime.AddRef();
			}

			public void Dispose()
			{
				_lifetime?.Release();
				_lifetime = null;
			}
		}

		readonly object _lockObject = new object();
		readonly ILogger _logger;
		readonly ILoggerFactory _loggerFactory;
		readonly Func<IServiceProvider, IHordeClient>? _createClient;
		readonly List<Task> _disposeTasks = new List<Task>();

		HordeClientLifetime? _lifetime;
		HordeClientLifetime? _nonInteractiveLifetime;
		bool _disposed;
		Task? _disposeTask;

		/// <summary>
		/// Event signalled whenever the connection state changes
		/// </summary>
		public event Action? OnStateChanged;

		/// <summary>
		/// Event signalled whenever the access token state changes
		/// </summary>
		public event Action? OnAccessTokenStateChanged;

		/// <summary>
		/// Constructor
		/// </summary>
		public HordeClientProvider(ILoggerFactory loggerFactory)
			: this(loggerFactory, null)
		{
		}

		internal HordeClientProvider(ILoggerFactory loggerFactory, Func<IServiceProvider, IHordeClient>? createClient)
		{
			_logger = loggerFactory.CreateLogger<HordeClientProvider>();
			_loggerFactory = loggerFactory;
			_createClient = createClient;

			CreateLifetime();
		}

		/// <inheritdoc/>
		public ValueTask DisposeAsync()
		{
			lock (_lockObject)
			{
				if (_disposeTask == null)
				{
					_disposed = true;
					DestroyLifetime();
					_disposeTask = Task.WhenAll(_disposeTasks);
				}
				return new ValueTask(_disposeTask);
			}
		}

		/// <inheritdoc/>
		public IHordeClientRef? GetClientRef()
		{
			lock (_lockObject)
			{
				if (_disposed || _lifetime == null)
				{
					return null;
				}
				else
				{
					return new HordeClientRef(_lifetime);
				}
			}
		}

		/// <inheritdoc/>
		public IHordeClientRef? GetNonInteractiveClientRef()
		{
			lock (_lockObject)
			{
				if (_disposed || _lifetime == null)
				{
					return null;
				}

				// An idle client without a valid token may hold a cached silent failure. Replace it so the next ref retries.
				if (_nonInteractiveLifetime != null && !_nonInteractiveLifetime.HasClientRefs && !_nonInteractiveLifetime.Client.HasValidAccessToken())
				{
					DestroyNonInteractiveLifetime();
					AsyncUtils.RemoveCompleteTasks(_disposeTasks);
				}

				_nonInteractiveLifetime ??= CreateLifetime(_lifetime.Client.ServerUrl);
				return _nonInteractiveLifetime == null ? null : new HordeClientRef(_nonInteractiveLifetime);
			}
		}

		/// <inheritdoc/>
		public void Reset()
		{
			lock (_lockObject)
			{
				if (_disposed)
				{
					return;
				}
				DestroyLifetime();
				CreateLifetime();
			}

			OnStateChanged?.Invoke();
		}

		void OnAccessTokenStateChangedInternal()
		{
			lock (_lockObject)
			{
				// A completed silent failure is cached until reset. New refs must see credentials saved by sign-in.
				DestroyNonInteractiveLifetime();
				AsyncUtils.RemoveCompleteTasks(_disposeTasks);
			}
			OnAccessTokenStateChanged?.Invoke();
		}

		void CreateLifetime()
		{
			Debug.Assert(_lifetime == null);

			_lifetime = CreateLifetime(null);
			if (_lifetime != null)
			{
				_lifetime.Client.OnAccessTokenStateChanged += OnAccessTokenStateChangedInternal;
			}
		}

		HordeClientLifetime? CreateLifetime(Uri? serverUrl)
		{
			try
			{
				return new HordeClientLifetime(_loggerFactory, serverUrl, _createClient);
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Unable to create Horde client lifetime: {Message}", ex.Message);
				return null;
			}
		}

		void DestroyLifetime()
		{
			if (_lifetime != null)
			{
				_lifetime.Client.OnAccessTokenStateChanged -= OnAccessTokenStateChangedInternal;
				_disposeTasks.Add(_lifetime.DisposeAsync().AsTask());
				_lifetime = null;
			}

			DestroyNonInteractiveLifetime();
			AsyncUtils.RemoveCompleteTasks(_disposeTasks);
		}

		void DestroyNonInteractiveLifetime()
		{
			if (_nonInteractiveLifetime != null)
			{
				_disposeTasks.Add(_nonInteractiveLifetime.DisposeAsync().AsTask());
				_nonInteractiveLifetime = null;
			}
		}
	}
}
