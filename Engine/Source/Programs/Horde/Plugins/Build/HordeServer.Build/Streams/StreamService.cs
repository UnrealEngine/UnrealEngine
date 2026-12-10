// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Streams;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;

namespace HordeServer.Streams
{
	/// <summary>
	/// Hosted service that is the place for periodic stream maintenance. For now it records which streams are in the
	/// loaded config every hour, so retention can later tell how long a stream has been missing from it. It never deletes anything.
	/// </summary>
	public sealed class StreamService : IHostedService, IAsyncDisposable
	{
		readonly IStreamCollection _streamCollection;
		readonly ITicker _ticker;
		readonly ILogger _logger;

		/// <summary>
		/// Constructor
		/// </summary>
		public StreamService(IStreamCollection streamCollection, IClock clock, ILogger<StreamService> logger)
		{
			_streamCollection = streamCollection;
			_ticker = clock.AddSharedTicker<StreamService>(TimeSpan.FromHours(1.0), TickAsync, logger);
			_logger = logger;
		}

		/// <inheritdoc/>
		public ValueTask DisposeAsync() => _ticker.DisposeAsync();

		/// <inheritdoc/>
		public Task StartAsync(CancellationToken cancellationToken) => _ticker.StartAsync();

		/// <inheritdoc/>
		public Task StopAsync(CancellationToken cancellationToken) => _ticker.StopAsync();

		internal async ValueTask TickAsync(CancellationToken cancellationToken)
		{
			try
			{
				await _streamCollection.RecordConfigPresenceAsync(cancellationToken);
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				_logger.LogWarning(ex, "Unable to record stream config presence: {Message}", ex.Message);
			}
		}
	}
}
