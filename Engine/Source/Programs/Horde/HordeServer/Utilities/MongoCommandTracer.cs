// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
using Microsoft.Extensions.Logging;
using MongoDB.Bson;
using MongoDB.Driver.Core.Configuration;
using MongoDB.Driver.Core.Events;
using OpenTelemetry.Trace;

namespace HordeServer.Utilities;

/// <summary>
/// OpenTelemetry-based tracer listening for MongoDB command events
///
/// A find that returns a cursor keeps its span open until the cursor is exhausted or killed. The getMore and killCursors
/// commands for that cursor get no span of their own; they are counted on the find span (db.getMoreCount, db.cursorKilled),
/// and their server time is added to its db.durationMs. Cursors of other commands (such as aggregate) are not tracked, so
/// their getMore commands get a span each.
/// </summary>
public class MongoCommandTracer
{
	private readonly ConcurrentDictionary<int, TelemetrySpan> _requestToSpans = new();
	private readonly ConcurrentDictionary<long, OperationSpanEntry> _operationToSpans = new();
	private readonly Dictionary<string, MongoCommand> _strToCommand = new();
	private readonly Tracer _tracer;
	private readonly ILogger<MongoCommandTracer> _logger;
	private readonly ConcurrentDictionary<string, byte> _unhandledCommands = new();

	private sealed class OperationSpanEntry(TelemetrySpan span, int requestId)
	{
		public TelemetrySpan Span { get; } = span;
		public int RequestId { get; } = requestId;
		public int GetMoreCount { get; set; }
		public TimeSpan Duration { get; set; }
	}
	private record MongoCommand(MongoCommandType Type, string Name, string? StatementFieldName, string? CollectionFieldName = null);

	private enum MongoCommandType
	{
		Aggregate,
		CreateIndexes,
		Delete,
		Distinct,
		Find,
		FindAndModify,
		GetLastError,
		GetMore,
		Insert,
		IsMaster,
		KillCursors,
		ListIndexes,
		Ping,
		SaslContinue,
		SaslStart,
		Update,
	}

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="tracer">Tracer</param>
	/// <param name="logger">Logger</param>
	public MongoCommandTracer(Tracer tracer, ILogger<MongoCommandTracer> logger)
	{
		_tracer = tracer;
		_logger = logger;

		List<MongoCommand> commands = [
			new MongoCommand(MongoCommandType.Aggregate, "aggregate", "aggregate"),
			new MongoCommand(MongoCommandType.CreateIndexes, "createIndexes", "createIndexes"),
			new MongoCommand(MongoCommandType.Delete, "delete", "deletes", "delete"),
			new MongoCommand(MongoCommandType.Distinct, "distinct", null),
			new MongoCommand(MongoCommandType.Find, "find", "filter", "find"),
			new MongoCommand(MongoCommandType.FindAndModify, "findAndModify", "query", "findAndModify"),
			new MongoCommand(MongoCommandType.GetLastError, "getLastError", null),
			new MongoCommand(MongoCommandType.GetMore, "getMore", null, "collection"),
			new MongoCommand(MongoCommandType.Insert, "insert", null, "insert"),
			new MongoCommand(MongoCommandType.IsMaster, "isMaster", null),
			new MongoCommand(MongoCommandType.KillCursors, "killCursors", null),
			new MongoCommand(MongoCommandType.ListIndexes, "listIndexes", "listIndexes"),
			new MongoCommand(MongoCommandType.Ping, "ping", null),
			new MongoCommand(MongoCommandType.SaslContinue, "saslContinue", null),
			new MongoCommand(MongoCommandType.SaslStart, "saslStart", null),
			new MongoCommand(MongoCommandType.Update, "update", "updates", "update"),
		];

		foreach (MongoCommand cmd in commands)
		{
			_strToCommand[cmd.Name] = cmd;
		}
	}

	/// <summary>
	/// Registers event listeners from MongoDB's client
	/// </summary>
	/// <param name="clusterBuilder">A MongoDB cluster builder</param>
	public void Register(ClusterBuilder clusterBuilder)
	{
		clusterBuilder.Subscribe<CommandStartedEvent>(OnEvent);
		clusterBuilder.Subscribe<CommandSucceededEvent>(OnEvent);
		clusterBuilder.Subscribe<CommandFailedEvent>(OnEvent);
	}
	
	internal IReadOnlySet<TelemetrySpan> GetSpans()
	{
		HashSet<TelemetrySpan> spans = [.._requestToSpans.Values];
		return spans.Union(_operationToSpans.Values.Select(x => x.Span)).ToHashSet();
	}

	internal TelemetrySpan GetSpanByRequestId(int requestId)
	{
		return _requestToSpans[requestId];
	}
	
	internal TelemetrySpan GetSpanByOperationId(long operationId)
	{
		return _operationToSpans[operationId].Span;
	}
	
	internal void OnEvent(CommandStartedEvent ev)
	{
		string? GetString(string fieldName)
		{
			return ev.Command.TryGetValue(fieldName, out BsonValue value) ? value.ToString() : null;
		}
		
		try
		{
			MongoCommand? command = ResolveCommand(ev.CommandName);
			if (command == null)
			{
				return;
			}

			// Commands continuing a cursor opened by a traced command are recorded on that command's span
			if (command.Type is MongoCommandType.GetMore or MongoCommandType.KillCursors && ev.OperationId != null && _operationToSpans.ContainsKey(ev.OperationId.Value))
			{
				return;
			}

			string name = command.Name;
			string? collectionName = GetString(command.CollectionFieldName ?? command.Name);
			string? statement = command.StatementFieldName != null && ev.Command.TryGetValue(command.StatementFieldName, out BsonValue statementValue) ? RedactStatement(statementValue) : null;
			
			if (collectionName != null)
			{
				name = $"{collectionName}.{command.Name}";
			}

			SpanAttributes sa = new();
			sa.Add("type", "db");
			sa.Add("operation.name", name);
			sa.Add("service.name", OpenTelemetryTracers.MongoDbName);
			
			// OpenTelemetry MongoDB conventions https://opentelemetry.io/docs/specs/semconv/database/mongodb/
			sa.Add("db.system", "mongodb");
			sa.Add("db.name", ev.DatabaseNamespace.ToString());
			sa.Add("db.operationId", ev.OperationId ?? -1);
			sa.Add("db.requestId", ev.RequestId);
			sa.Add("db.serviceId", ev.ServiceId?.ToString());
			sa.Add("db.endpoint", ev.ConnectionId?.ServerId.EndPoint.ToString());
			
			TelemetrySpan span = _tracer.StartActiveSpan(name, SpanKind.Client, parentContext: Tracer.CurrentSpan.Context, sa);
			
			if (collectionName != null)
			{
				span.SetAttribute("db.mongodb.collection", collectionName);
			}
			
			if (statement != null)
			{
				span.SetAttribute("db.statement", statement.Length > 200 ? statement[..200] : statement);
			}

			_requestToSpans.TryAdd(ev.RequestId, span);
			if (command.Type == MongoCommandType.Find && ev.OperationId != null)
			{
				_operationToSpans.TryAdd(ev.OperationId.Value, new OperationSpanEntry(span, ev.RequestId));
			}
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception when capturing MongoDB span");
		}
	}
	
	/// <summary>
	/// Field names whose values must never be exported as part of a span statement
	/// </summary>
	private static readonly HashSet<string> s_sensitiveFields = new(StringComparer.OrdinalIgnoreCase)
	{
		"SecretToken",
		"PasswordHash",
		"PasswordSalt",
		"SessionKey",
		"EnrollmentKey",
		"JwtSigningKey",
		"RsaParameters",
	};

	/// <summary>
	/// Renders a command statement for use as a span attribute, replacing the values of sensitive fields (such as
	/// service account tokens) with a placeholder so they never reach the tracing backend. Everything else is kept.
	/// </summary>
	/// <param name="value">The statement value from the command document</param>
	/// <returns>The statement with sensitive values redacted</returns>
	internal static string RedactStatement(BsonValue value)
	{
		return RedactValue(value).ToString()!;
	}

	private static BsonValue RedactValue(BsonValue value)
	{
		switch (value)
		{
			case BsonDocument document:
				BsonDocument result = new();
				foreach (BsonElement element in document)
				{
					result.Add(element.Name, s_sensitiveFields.Contains(element.Name) ? "<redacted>" : RedactValue(element.Value));
				}
				return result;
			case BsonArray array:
				return new BsonArray(array.Select(RedactValue));
			default:
				return value;
		}
	}

	internal void OnEvent(CommandSucceededEvent ev)
	{
		try
		{
			MongoCommand? command = ResolveCommand(ev.CommandName);
			if (command == null)
			{
				return;
			}

			if (TryGetCursorEntry(command, ev.OperationId, ev.RequestId, out OperationSpanEntry? entry))
			{
				entry.Duration += ev.Duration;
				if (command.Type == MongoCommandType.GetMore)
				{
					entry.GetMoreCount++;
				}

				bool cursorKilled = command.Type == MongoCommandType.KillCursors;
				if (cursorKilled || GetCursorId(ev.Reply) is not > 0)
				{
					// Cursor exhausted or killed, end the span for the entire operation
					EndCursorSpan(ev.OperationId!.Value, entry, Status.Ok, waitedMs: GetBsonDocumentLong(ev.Reply, "waitedMS"), cursorKilled: cursorKilled);
				}

				// Otherwise keep the span open, waiting for subsequent "getMore" replies
			}
			else
			{
				long? waitedMs = command.Type is MongoCommandType.GetMore ? GetBsonDocumentLong(ev.Reply, "waitedMS") : null;
				EndSpan(ev.RequestId, ev.OperationId, Status.Ok, ev.Duration, waitedMs: waitedMs);
			}
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception when ending MongoDB span");
		}
	}
	
	internal void OnEvent(CommandFailedEvent ev)
	{
		try
		{
			// Cancellations and lost duplicate key races are expected and handled by callers, so are not errors
			bool expected = ev.Failure is OperationCanceledException || ev.Failure.IsDuplicateKeyError();
			Status status = expected ? Status.Unset : Status.Error.WithDescription(ev.Failure.Message);

			MongoCommand? command = ResolveCommand(ev.CommandName);
			if (command != null && TryGetCursorEntry(command, ev.OperationId, ev.RequestId, out OperationSpanEntry? entry))
			{
				entry.Duration += ev.Duration;
				EndCursorSpan(ev.OperationId!.Value, entry, status, ev.Failure, cursorKilled: command.Type == MongoCommandType.KillCursors);
				return;
			}

			EndSpan(ev.RequestId, ev.OperationId, status, ev.Duration, ev.Failure);
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception when ending MongoDB span");
		}
	}

	/// <summary>
	/// Finds the tracked cursor a command belongs to: the find that opened it, or a getMore or killCursors continuing it
	/// </summary>
	private bool TryGetCursorEntry(MongoCommand command, long? operationId, int requestId, [NotNullWhen(true)] out OperationSpanEntry? entry)
	{
		entry = null;
		if (operationId == null || !_operationToSpans.TryGetValue(operationId.Value, out entry))
		{
			return false;
		}
		return command.Type switch
		{
			MongoCommandType.Find => entry.RequestId == requestId,
			MongoCommandType.GetMore or MongoCommandType.KillCursors => true,
			_ => false,
		};
	}

	private void EndCursorSpan(long operationId, OperationSpanEntry entry, Status status, Exception? exception = null, long? waitedMs = null, bool cursorKilled = false)
	{
		if (entry.GetMoreCount > 0)
		{
			entry.Span.SetAttribute("db.getMoreCount", entry.GetMoreCount);
		}
		if (cursorKilled)
		{
			entry.Span.SetAttribute("db.cursorKilled", true);
		}
		EndSpan(entry.RequestId, operationId, status, entry.Duration, exception, waitedMs);
	}

	private MongoCommand? ResolveCommand(string name)
	{
		if (_strToCommand.TryGetValue(name, out MongoCommand? command))
		{
			return command;
		}

		// Ensure logging is done once per command by storing which type has been logged
		if (_unhandledCommands.TryAdd(name, 0))
		{
			_logger.LogInformation("Trace handling for MongoDB command {Command} is not implemented. Ignoring", name);
		}

		return null;
	}
	
	private void EndSpan(int reqId, long? opId, Status status, TimeSpan? duration = null, Exception? exception = null, long? waitedMs = null)
	{
		if (_requestToSpans.TryRemove(reqId, out TelemetrySpan? span))
		{
			span.SetStatus(status);
			
			if (duration != null)
			{
				span.SetAttribute("db.durationMs", duration.Value.TotalMilliseconds);
			}
			
			if (exception != null)
			{
				span.RecordException(exception);
			}
			
			if (waitedMs != null)
			{
				span.SetAttribute("db.waitedMs", waitedMs.Value);
			}
			
			// Stopping an activity makes the activity that was current when it started current again. A cursor span can end
			// in a different context than it started (killCursors runs where the cursor is disposed), so keep that
			// context's current activity unless it is the span being ended.
			Activity? current = Activity.Current;
			span.End();
			span.Dispose();
			if (current == null || current.SpanId != span.Context.SpanId)
			{
				Activity.Current = current;
			}
		}

		// Only remove the cursor entry of this request; other commands may share the operation id
		if (opId != null && _operationToSpans.TryGetValue(opId.Value, out OperationSpanEntry? entry) && entry.RequestId == reqId)
		{
			_operationToSpans.TryRemove(new KeyValuePair<long, OperationSpanEntry>(opId.Value, entry));
		}
	}
	
	private static long? GetBsonDocumentLong(BsonDocument document, string key)
	{
		return document.TryGetPropertyValue(key, BsonType.Int64, out BsonValue? value) ? value.AsInt64 : null;
	}
	
	private static long? GetCursorId(BsonDocument replyDocument)
	{
		return replyDocument.TryGetPropertyValue("cursor", BsonType.Document, out BsonValue? cursorDoc)
			? GetBsonDocumentLong(cursorDoc.AsBsonDocument, "id")
			: null;
	}
}
