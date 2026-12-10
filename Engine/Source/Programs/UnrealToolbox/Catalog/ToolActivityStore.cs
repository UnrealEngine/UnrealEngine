// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	internal enum ToolActivityKind { Install, Update, Repair, Remove, OwnerInstall, OwnerRemove }
	internal enum ToolActivityOrigin { Unknown, User, Automatic, Application }
	internal enum ToolActivityOutcome { Unconfirmed, Succeeded, Failed, Cancelled, HandoffOpened }
	internal enum ToolActivityReason { None, Validation, OperationFailed, Cancelled, StateSave, Cleanup, ObservationUnavailable, WaitTimedOut, WaitFailed }

	internal sealed record ToolActivityRecord(Guid OperationId, ToolId ToolId, ToolActivityKind Kind, ToolActivityOrigin Origin,
		DateTimeOffset StartedAtUtc, DateTimeOffset? CompletedAtUtc, DateTimeOffset ObservedAtUtc,
		string? BeforeVersion, string? AfterVersion, string? Source, ToolActivityOutcome Outcome, ToolActivityReason Reason);

	/// <summary>Bounded device history. It does not own or resume installation operations.</summary>
	sealed class ToolActivityStore : IAsyncDisposable
	{
		const int PerToolLimit = 100;
		const int TotalLimit = 5000;
		static readonly JsonSerializerOptions s_options = new JsonSerializerOptions
		{
			PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
			PropertyNameCaseInsensitive = true,
			WriteIndented = true,
			Converters = { new JsonStringEnumConverter() },
		};

		readonly object _lockObject = new object();
		readonly FileReference _file;
		readonly ILogger<ToolActivityStore> _logger;
		readonly CatalogStateWriter _writer;
		readonly Func<DateTimeOffset> _utcNow;
		[SuppressMessage("Usage", "CA2213:Disposable fields should be disposed", Justification = "An admitted reload may still own this gate during shutdown. No native wait handle is created.")]
		readonly SemaphoreSlim _fileGate = new SemaphoreSlim(1);
		readonly Dictionary<Guid, ToolActivityRecord> _records = new Dictionary<Guid, ToolActivityRecord>();
		readonly HashSet<Guid> _sessionIds = new HashSet<Guid>();
		readonly Task _initialLoad;
		Task _writeTask = Task.CompletedTask;
		long _generation;
		long _savedGeneration;
		bool _writing;
		bool _stopping;
		string? _readError;
		string? _writeError;

		public event Action? Changed;
		public DateTimeOffset UtcNow => _utcNow();
		public string? Error
		{
			get
			{
				lock (_lockObject)
				{
					return _readError ?? _writeError;
				}
			}
		}

		public ToolActivityStore(ILogger<ToolActivityStore> logger)
			: this(FileReference.Combine(Program.DataDir, "ToolActivity.json"), logger)
		{
		}

		internal ToolActivityStore(FileReference file, ILogger<ToolActivityStore> logger, CatalogStateWriter? writer = null, Func<DateTimeOffset>? utcNow = null)
		{
			_file = file;
			_logger = logger;
			_writer = writer ?? ((target, data, token) => FileTransaction.WriteAllBytesAsync(target, data, token));
			_utcNow = utcNow ?? (() => DateTimeOffset.UtcNow);
			_initialLoad = Task.Run(LoadAsync);
		}

		public IReadOnlyList<ToolActivityRecord> GetRecords(ToolId id)
		{
			lock (_lockObject)
			{
				return _records.Values.Where(record => record.ToolId == id)
					.OrderByDescending(record => record.StartedAtUtc).ThenByDescending(record => record.ObservedAtUtc).ToArray();
			}
		}

		public Task Initialized => _initialLoad;

		public void Record(ToolActivityRecord record)
		{
			if (record.ToolId.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase))
			{
				return;
			}
			lock (_lockObject)
			{
				if (_stopping)
				{
					return;
				}
				_records[record.OperationId] = record with
				{
					BeforeVersion = Limit(record.BeforeVersion, 256),
					AfterVersion = Limit(record.AfterVersion, 256),
					Source = Limit(record.Source, 128),
				};
				_sessionIds.Add(record.OperationId);
				Prune();
				_generation++;
				StartWriter();
			}
			NotifyChanged();
		}

		static string? Limit(string? value, int length) => value?.Length > length ? value[..length] : value;

		void Prune()
		{
			HashSet<Guid> keep = _records.Values.OrderByDescending(record => record.StartedAtUtc)
				.ThenByDescending(record => record.ObservedAtUtc).GroupBy(record => record.ToolId)
				.SelectMany(group => group.Take(PerToolLimit)).OrderByDescending(record => record.StartedAtUtc)
				.ThenByDescending(record => record.ObservedAtUtc).Take(TotalLimit).Select(record => record.OperationId).ToHashSet();
			foreach (Guid id in _records.Keys.Where(id => !keep.Contains(id)).ToArray())
			{
				_records.Remove(id);
				_sessionIds.Remove(id);
			}
		}

		async Task LoadAsync()
		{
			await _fileGate.WaitAsync().ConfigureAwait(false);
			try
			{
				byte[]? data = await FileTransaction.ReadAllBytesAsync(_file).ConfigureAwait(false);
				if (data == null && FileReference.Exists(_file))
				{
					throw new IOException("The activity file could not be read.");
				}
				ToolActivityRecord[] loaded = data == null ? Array.Empty<ToolActivityRecord>()
					: JsonSerializer.Deserialize<ToolActivityRecord[]>(data, s_options) ?? throw new JsonException("Activity must contain a record array.");
				if (loaded.Any(record => record == null || record.OperationId == Guid.Empty || record.ToolId.IsEmpty
					|| !Enum.IsDefined(record.Kind) || !Enum.IsDefined(record.Origin) || !Enum.IsDefined(record.Outcome) || !Enum.IsDefined(record.Reason)))
				{
					throw new JsonException("Activity contains an invalid record.");
				}
				lock (_lockObject)
				{
					foreach (ToolActivityRecord record in loaded.OrderBy(record => record.ObservedAtUtc))
					{
						if (!_sessionIds.Contains(record.OperationId) && !record.ToolId.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase))
						{
							_records[record.OperationId] = record with
							{
								BeforeVersion = Limit(record.BeforeVersion, 256), AfterVersion = Limit(record.AfterVersion, 256), Source = Limit(record.Source, 128),
							};
						}
					}
					Prune();
					_readError = null;
				}
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to read local tool activity");
				lock (_lockObject)
				{
					_readError = "Local history could not be read. The existing file is preserved. Current-session records remain available.";
				}
			}
			finally
			{
				_fileGate.Release();
				NotifyChanged();
			}
		}

		// Caller holds the store lock. Coalescing bounds the writer queue while storage is slow.
		void StartWriter()
		{
			if (!_writing)
			{
				_writing = true;
				_writeTask = Task.Run(WriteLoopAsync);
			}
		}

		async Task WriteLoopAsync()
		{
			await _initialLoad.ConfigureAwait(false);
			while (true)
			{
				await _fileGate.WaitAsync().ConfigureAwait(false);
				long generation = 0;
				ToolActivityRecord[] records;
				try
				{
					lock (_lockObject)
					{
						if (_readError != null || _generation == _savedGeneration)
						{
							_writing = false;
							return;
							}
						generation = _generation;
						records = _records.Values.OrderBy(record => record.StartedAtUtc).ToArray();
					}
					byte[] data = JsonSerializer.SerializeToUtf8Bytes(records, s_options);
					DirectoryReference.CreateDirectory(_file.Directory);
					await _writer(_file, data, CancellationToken.None).ConfigureAwait(false);
					lock (_lockObject)
					{
						_savedGeneration = generation;
						_writeError = null;
					}
				}
				catch (Exception exception)
				{
					_logger.LogWarning(exception, "Unable to save local tool activity");
					lock (_lockObject)
					{
						_writeError = "Some local history has not been saved. Current-session records remain available. A later write or Reload history retries saving.";
						if (generation == 0 || _generation == generation)
						{
							_writing = false;
							return;
						}
					}
				}
				finally
				{
					_fileGate.Release();
					NotifyChanged();
				}
			}
		}

		public async Task ReloadAsync(CancellationToken cancellationToken)
		{
			await _initialLoad.WaitAsync(cancellationToken).ConfigureAwait(false);
			await Task.Run(LoadAsync, cancellationToken).ConfigureAwait(false);
			lock (_lockObject)
			{
				if (!_stopping)
				{
					StartWriter();
				}
			}
		}

		public async Task FlushAsync(CancellationToken cancellationToken = default)
		{
			await _initialLoad.WaitAsync(cancellationToken).ConfigureAwait(false);
			while (true)
			{
				Task write;
				lock (_lockObject)
				{
					write = _writeTask;
				}
				await write.WaitAsync(cancellationToken).ConfigureAwait(false);
				lock (_lockObject)
				{
					if (ReferenceEquals(write, _writeTask))
					{
						return;
					}
				}
			}
		}

		void NotifyChanged()
		{
			foreach (Delegate handler in Changed?.GetInvocationList() ?? Array.Empty<Delegate>())
			{
				try
				{
					((Action)handler)();
				}
				catch (Exception exception)
				{
					_logger.LogWarning(exception, "A local tool activity notification failed");
				}
			}
		}

		public async ValueTask DisposeAsync()
		{
			lock (_lockObject)
			{
				_stopping = true;
			}
			await FlushAsync().ConfigureAwait(false);
			// A reload may still hold the read gate. Do not dispose it under that reader.
		}
	}
}
