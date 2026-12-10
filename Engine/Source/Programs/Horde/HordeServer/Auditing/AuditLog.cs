// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Text;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using EpicGames.Core;
using HordeServer.Server;
using HordeServer.Utilities;
using Microsoft.Extensions.Logging;
using MongoDB.Bson;
using MongoDB.Bson.Serialization.Attributes;
using MongoDB.Driver;

namespace HordeServer.Auditing
{
	class AuditLog<TSubject> : IAuditLog<TSubject>, IAsyncDisposable
	{
		class AuditLogMessage : IAuditLogMessage<TSubject>
		{
			public ObjectId Id { get; set; }

			[BsonElement("s")]
			public TSubject Subject { get; set; }

			[BsonElement("t")]
			public DateTime TimeUtc { get; set; }

			[BsonElement("l")]
			public LogLevel Level { get; set; }

			[BsonElement("d")]
			public string Data { get; set; }

			public AuditLogMessage()
			{
				Subject = default!;
				Data = String.Empty;
			}

			public AuditLogMessage(TSubject subject, DateTime timeUtc, LogLevel level, string data)
			{
				Id = ObjectId.GenerateNewId();
				Subject = subject;
				TimeUtc = timeUtc;
				Level = level;
				Data = data;
			}
		}

		/// <summary>
		/// Item queued for the background writer: a message to write, or a flush request to complete once every
		/// item queued before it has been written.
		/// </summary>
		readonly record struct QueueItem(AuditLogMessage? Message, TaskCompletionSource? FlushEvent);

		class AuditLogChannel : IAuditLogChannel<TSubject>
		{
			sealed class Scope : IDisposable
			{
				readonly AuditLogChannel _owner;

				public LogEvent Message { get; }

				public Scope(AuditLogChannel owner, LogEvent message)
				{
					_owner = owner;
					Message = message;

					_owner._scopes.Add(this);
				}

				public void Dispose() => _owner._scopes.Remove(this);
			}

			public readonly AuditLog<TSubject> Outer;
			public TSubject Subject { get; }

			readonly List<Scope> _scopes = new List<Scope>();

			public AuditLogChannel(AuditLog<TSubject> outer, TSubject subject)
			{
				Outer = outer;
				Subject = subject;
			}

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => new Scope(this, LogEvent.FromState(LogLevel.Information, default, state, null, (x, y) => x?.ToString() ?? String.Empty));

			public bool IsEnabled(LogLevel logLevel) => true;

			LogEvent CreateEvent<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				LogEvent logEvent = LogEvent.FromState(logLevel, eventId, state, exception, formatter);
				if (_scopes.Count > 0)
				{
					StringBuilder message = new StringBuilder();
					StringBuilder format = new StringBuilder();
					Dictionary<string, object?> properties = new Dictionary<string, object?>(StringComparer.Ordinal);

					for (int idx = 0; idx < _scopes.Count; idx++)
					{
						message.Append('[');
						format.Append('[');
						AppendMessage(_scopes[idx].Message, idx + 1, message, format, properties);
						message.Append(']');
						format.Append(']');
					}

					message.Append(' ');
					format.Append(' ');

					AppendMessage(logEvent, 0, message, format, properties);

					logEvent.Message = message.ToString();
					logEvent.Format = format.ToString();
					logEvent.Properties = properties;
				}
				return logEvent;
			}

			static void AppendMessage(LogEvent logEvent, int id, StringBuilder message, StringBuilder format, Dictionary<string, object?> properties)
			{
				message.Append(logEvent.Message);
				if (logEvent.Format == null)
				{
					format.Append($"{{_scope{id}}}");
					properties.Add($"_scope{id}", logEvent.Message);
				}
				else
				{
					format.Append(logEvent.Format);
					if (logEvent.Properties != null)
					{
						foreach (KeyValuePair<string, object?> item in logEvent.Properties)
						{
							properties[item.Key] = item.Value;
						}
					}
				}
			}

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				DateTime time = DateTime.UtcNow;

				LogEvent logEvent = CreateEvent(logLevel, eventId, state, exception, formatter);
				string data = logEvent.ToJson();
				AuditLogMessage message = new AuditLogMessage(Subject, time, logLevel, data);
				Outer._messageChannel.Writer.TryWrite(new QueueItem(message, null));

#pragma warning disable CA2254 // Template should be a static expression
				using (IDisposable? _ = Outer._logger.BeginScope($"Subject: {{{Outer._subjectProperty}}}", Subject))
				{
					Outer._logger.Log(logLevel, eventId, state, exception, formatter);
				}
#pragma warning restore CA2254 // Template should be a static expression
			}

			public IAsyncEnumerable<IAuditLogMessage> FindAsync(DateTime? minTime, DateTime? maxTime, int? index, int? count, CancellationToken cancellationToken = default)
				=> Outer.FindAsync(Subject, minTime, maxTime, index, count, cancellationToken);

			public Task<long> DeleteAsync(DateTime? minTime, DateTime? maxTime, CancellationToken cancellationToken = default)
				=> Outer.DeleteAsync(Subject, minTime, maxTime, cancellationToken);

			public Task FlushAsync(CancellationToken cancellationToken)
				=> Outer.FlushAsync(cancellationToken);
		}

		readonly IMongoCollection<AuditLogMessage> _messages;
		readonly Channel<QueueItem> _messageChannel;
		readonly string _subjectProperty;
		readonly ILogger _logger;
		readonly CancellationTokenSource _cancellationTokenSource = new CancellationTokenSource();
		readonly Task _backgroundTask;
		readonly TimeSpan _shutdownTimeout;
		readonly Func<CancellationToken, Task>? _writeMessagesOverride;

		int _disposed;

		public IAuditLogChannel<TSubject> this[TSubject subject] => new AuditLogChannel(this, subject);

		public AuditLog(IMongoService mongoService, string collectionName, string subjectProperty, ILogger logger)
			: this(mongoService, collectionName, subjectProperty, logger, TimeSpan.FromSeconds(30.0), null)
		{
		}

		internal AuditLog(IMongoService mongoService, string collectionName, string subjectProperty, ILogger logger, TimeSpan shutdownTimeout, Func<CancellationToken, Task>? writeMessagesOverride)
		{
			if (shutdownTimeout <= TimeSpan.Zero)
			{
				throw new ArgumentOutOfRangeException(nameof(shutdownTimeout));
			}

			List<MongoIndex<AuditLogMessage>> indexes = new List<MongoIndex<AuditLogMessage>>();
			indexes.Add(builder => builder.Ascending(x => x.Subject).Descending(x => x.TimeUtc));

			_messages = mongoService.GetCollection<AuditLogMessage>(collectionName, indexes);

			_messageChannel = Channel.CreateUnbounded<QueueItem>();
			_subjectProperty = subjectProperty;
			_logger = logger;
			_shutdownTimeout = shutdownTimeout;
			_writeMessagesOverride = writeMessagesOverride;

			_backgroundTask = WriteMessagesAsync(_cancellationTokenSource.Token);
		}

		public async ValueTask DisposeAsync()
		{
			if (Interlocked.Exchange(ref _disposed, 1) != 0)
			{
				return;
			}

			_messageChannel.Writer.TryComplete();
			try
			{
				await _backgroundTask.WaitAsync(_shutdownTimeout);
			}
			catch (TimeoutException) when (!_backgroundTask.IsCompleted)
			{
				await CancelLateBackgroundTaskAsync();
				return;
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Audit log writer failed while draining messages during shutdown");
				_cancellationTokenSource.Dispose();
				throw;
			}

			_cancellationTokenSource.Dispose();
		}

		/// <summary>
		/// Cancels a writer that did not drain within the shutdown timeout, then waits a second timeout for it
		/// to stop. Only throws if the writer ignores cancellation, since it may still write after disposal.
		/// </summary>
		async Task CancelLateBackgroundTaskAsync()
		{
			_logger.LogError("Timed out after {Timeout} while draining audit log messages during shutdown; cancelling writer", _shutdownTimeout);

			Task cancellationTask = _cancellationTokenSource.CancelAsync();
			try
			{
				await Task.WhenAll(cancellationTask, _backgroundTask).WaitAsync(_shutdownTimeout);
			}
			catch (Exception ex)
			{
				if (!_backgroundTask.IsCompleted)
				{
					_ = ObserveLateBackgroundTaskAsync(cancellationTask);
					throw new TimeoutException($"Audit log writer did not stop within {_shutdownTimeout} after shutdown was cancelled", ex);
				}
				if (ex is not OperationCanceledException)
				{
					_logger.LogError(ex, "Audit log writer failed after shutdown timed out");
				}
			}

			_cancellationTokenSource.Dispose();
		}

		async Task ObserveLateBackgroundTaskAsync(Task cancellationTask)
		{
			try
			{
				await Task.WhenAll(cancellationTask, _backgroundTask);
			}
			catch (OperationCanceledException) when (_cancellationTokenSource.IsCancellationRequested)
			{
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Audit log writer failed after shutdown timed out");
			}
			finally
			{
				_cancellationTokenSource.Dispose();
			}
		}

		void DrainQueue(List<AuditLogMessage> newMessages, List<TaskCompletionSource> flushEvents)
		{
			while (_messageChannel.Reader.TryRead(out QueueItem item))
			{
				if (item.Message != null)
				{
					newMessages.Add(item.Message);
				}
				if (item.FlushEvent != null)
				{
					flushEvents.Add(item.FlushEvent);
				}
			}
		}

		async Task WriteBatchAndCompleteFlushesAsync(List<AuditLogMessage> newMessages, List<TaskCompletionSource> flushEvents, CancellationToken cancellationToken)
		{
			try
			{
				if (newMessages.Count > 0)
				{
					await WriteBatchAsync(newMessages, cancellationToken);
				}
			}
			catch (Exception ex)
			{
				// Fail the waiting flushes rather than leaving them blocked on a writer that has stopped
				foreach (TaskCompletionSource flushEvent in flushEvents)
				{
					flushEvent.TrySetException(ex);
				}
				throw;
			}

			foreach (TaskCompletionSource flushEvent in flushEvents)
			{
				flushEvent.TrySetResult();
			}
		}

		async Task WriteBatchAsync(List<AuditLogMessage> newMessages, CancellationToken cancellationToken)
		{
			if (_writeMessagesOverride == null)
			{
				await _messages.InsertManyAsync(newMessages, null, cancellationToken);
			}
			else
			{
				await _writeMessagesOverride(cancellationToken);
			}
		}

		async Task WriteMessagesAsync(CancellationToken cancellationToken)
		{
			try
			{
				while (await _messageChannel.Reader.WaitToReadAsync(cancellationToken))
				{
					List<AuditLogMessage> newMessages = new();
					List<TaskCompletionSource> flushEvents = new();
					DrainQueue(newMessages, flushEvents);
					await WriteBatchAndCompleteFlushesAsync(newMessages, flushEvents, cancellationToken);
				}
			}
			catch (Exception ex)
			{
				// Nothing will read the queue once the writer stops. Close it first so later flushes fail instead of
				// queueing, then fail the flushes that were queued behind the failed batch.
				_messageChannel.Writer.TryComplete(ex);
				List<AuditLogMessage> unwrittenMessages = new();
				List<TaskCompletionSource> pendingFlushEvents = new();
				DrainQueue(unwrittenMessages, pendingFlushEvents);
				foreach (TaskCompletionSource flushEvent in pendingFlushEvents)
				{
					flushEvent.TrySetException(ex);
				}
				throw;
			}
		}

		public async Task FlushAsync(CancellationToken cancellationToken)
		{
			// The flush request travels through the queue behind every message logged before this call, so the
			// writer completes it only once those messages are written. A separate shared completion source could
			// be claimed by a batch that had already drained this request's wake-up, leaving it pending forever.
			TaskCompletionSource flushEvent = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			await _messageChannel.Writer.WriteAsync(new QueueItem(null, flushEvent), cancellationToken);
			await flushEvent.Task.WaitAsync(cancellationToken);
		}

		async IAsyncEnumerable<IAuditLogMessage<TSubject>> FindAsync(TSubject subject, DateTime? minTime = null, DateTime? maxTime = null, int? index = null, int? count = null, [EnumeratorCancellation] CancellationToken cancellationToken = default)
		{
			FilterDefinition<AuditLogMessage> filter = Builders<AuditLogMessage>.Filter.Eq(x => x.Subject, subject);
			if (minTime != null)
			{
				filter &= Builders<AuditLogMessage>.Filter.Gte(x => x.TimeUtc, minTime.Value);
			}
			if (maxTime != null)
			{
				filter &= Builders<AuditLogMessage>.Filter.Lte(x => x.TimeUtc, maxTime.Value);
			}

			using (IAsyncCursor<AuditLogMessage> cursor = await _messages.Find(filter).SortByDescending(x => x.TimeUtc).Range(index, count).ToCursorAsync(cancellationToken))
			{
				while (await cursor.MoveNextAsync(cancellationToken))
				{
					foreach (AuditLogMessage message in cursor.Current)
					{
						yield return message;
					}
				}
			}
		}

		async Task<long> DeleteAsync(TSubject subject, DateTime? minTime = null, DateTime? maxTime = null, CancellationToken cancellationToken = default)
		{
			FilterDefinition<AuditLogMessage> filter = Builders<AuditLogMessage>.Filter.Eq(x => x.Subject, subject);
			if (minTime != null)
			{
				filter &= Builders<AuditLogMessage>.Filter.Gte(x => x.TimeUtc, minTime.Value);
			}
			if (maxTime != null)
			{
				filter &= Builders<AuditLogMessage>.Filter.Lte(x => x.TimeUtc, maxTime.Value);
			}

			DeleteResult result = await _messages.DeleteManyAsync(filter, cancellationToken);
			return result.DeletedCount;
		}
	}

	class AuditLogFactory<TSubject> : IAuditLogFactory<TSubject>
	{
		readonly IMongoService _mongoService;
		readonly ILogger<AuditLog<TSubject>> _logger;

		public AuditLogFactory(IMongoService mongoService, ILogger<AuditLog<TSubject>> logger)
		{
			_mongoService = mongoService;
			_logger = logger;
		}

		public IAuditLog<TSubject> Create(string collectionName, string subjectProperty)
		{
			return new AuditLog<TSubject>(_mongoService, collectionName, subjectProperty, _logger);
		}
	}
}
