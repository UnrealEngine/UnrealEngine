// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
using System.Net;
using System.Threading;
using System.Threading.Tasks;
using HordeServer.Server;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Routing;
using MongoDB.Bson;
using MongoDB.Bson.Serialization;
using MongoDB.Driver;
using MongoDB.Driver.Core.Connections;
using MongoDB.Driver.Search;
using OpenTelemetry.Trace;

#pragma warning disable VSTHRD002 // Synchronous waits

namespace HordeServer.Utilities
{
	/// <summary>
	/// Stamps database operations issued while serving a request with a comment naming the authenticated
	/// user or service account, the route, and the trace id. The comment is echoed back by currentOp, making
	/// slow or runaway operations attributable to their caller. Disabled until <see cref="Enable"/> is
	/// called - a startup probe confirms the database accepts operation comments first, since Amazon
	/// DocumentDB support is not guaranteed.
	///
	/// Read operations issued while serving a request are also given a server-side time limit (maxTimeMS)
	/// when <see cref="DatabaseTimeoutConfig"/> enables it, independently of the comment probe.
	///
	/// Options objects passed by callers are stamped in place when they carry no comment or time limit;
	/// per-call options (the norm, including those the Find fluent interface creates) attribute correctly,
	/// while a shared options instance would retain the first request's comment and time limit.
	/// </summary>
	static class MongoOperationComments
	{
		static IHttpContextAccessor? s_httpContextAccessor;
		static volatile bool s_enabled;
		static Func<DatabaseTimeoutConfig?>? s_getDatabaseTimeout;

		/// <summary>
		/// Sets the accessor used to resolve the ambient request
		/// </summary>
		public static void Configure(IHttpContextAccessor httpContextAccessor)
			=> s_httpContextAccessor = httpContextAccessor;

		/// <summary>
		/// Activates stamping; called once the comment probe has succeeded
		/// </summary>
		public static void Enable()
			=> s_enabled = true;

		/// <summary>
		/// Sets the callback returning the current database timeout config. It is called for every operation, so it must
		/// not block, and should return null until the config has loaded.
		/// </summary>
		public static void ConfigureDatabaseTimeout(Func<DatabaseTimeoutConfig?>? getDatabaseTimeout)
			=> s_getDatabaseTimeout = getDatabaseTimeout;

		/// <summary>
		/// Error code Amazon DocumentDB 5.0 returns when an operation exceeds its maxTimeMS ("operation was interrupted").
		/// The driver does not map it, so it surfaces as a plain <see cref="MongoCommandException"/>.
		/// </summary>
		const int InterruptedErrorCode = 11601;

		/// <summary>
		/// Error code the DocumentDB 8.0 error code reference lists for operations cancelled for exceeding maxTimeMS (or for running
		/// too long or out of memory). AWS warns that error codes may change between major versions, so this covers an engine upgrade.
		/// MongoDB uses the same code for FileStreamFailed, so it only counts when the error comes from a DocumentDB server.
		/// </summary>
		const int DocumentDbExceededTimeLimitErrorCode = 39;

		/// <summary>
		/// Host name suffixes of Amazon DocumentDB cluster and instance endpoints, as used by the MongoDB drivers to detect it
		/// </summary>
		static readonly string[] s_documentDbHostSuffixes = { ".docdb.amazonaws.com", ".docdb-elastic.amazonaws.com" };

		/// <summary>
		/// Whether an exception means a database operation exceeded its server-side time limit. MongoDB reports it as code 50
		/// (MaxTimeMSExpired), which the driver maps to <see cref="MongoExecutionTimeoutException"/>; DocumentDB uses its own
		/// codes. Code 11601 is also returned for operations killed by an administrator, which is close enough to treat the same way.
		/// </summary>
		public static bool IsTimeLimitExceeded(Exception ex)
		{
			if (ex is MongoExecutionTimeoutException)
			{
				return true;
			}
			if (ex is MongoCommandException commandEx)
			{
				return commandEx.Code == InterruptedErrorCode || (commandEx.Code == DocumentDbExceededTimeLimitErrorCode && IsDocumentDbServer(commandEx.ConnectionId));
			}
			return false;
		}

		/// <summary>
		/// Whether a connection is to an Amazon DocumentDB server. Replica set discovery connects to the instance endpoints the
		/// cluster reports, so this holds even when the connection string names the cluster through a different host name.
		/// </summary>
		static bool IsDocumentDbServer(ConnectionId? connectionId)
		{
			string? host = connectionId?.ServerId?.EndPoint is DnsEndPoint dnsEndPoint ? dnsEndPoint.Host : null;
			return host != null && s_documentDbHostSuffixes.Any(x => host.EndsWith(x, StringComparison.OrdinalIgnoreCase));
		}

		/// <summary>
		/// Gets the server-side time limit for an operation issued now. Read operations issued while serving a request
		/// carry it as maxTimeMS, so the database aborts them when the limit expires. Cancelling an operation through its
		/// cancellation token only stops the client waiting; the database keeps executing it.
		///
		/// Amazon DocumentDB enforces maxTimeMS late. MongoDB checks for interruption inline as the operation runs, so it
		/// stops close to the limit. DocumentDB instead interrupts expired operations from a periodic sweeper (documented as
		/// running at five minute granularity), so an operation runs past its limit until the next sweep, and one that
		/// finishes before then is not interrupted at all. On the dev cluster, operations with a 1s limit were stopped after
		/// 2 to 29 seconds. DocumentDB also applies the limit to the initial command and to each getMore separately, not to
		/// the cursor as a whole. The limit is therefore a backstop for runaway operations, not a precise deadline.
		/// </summary>
		static TimeSpan? GetMaxTime()
		{
			DatabaseTimeoutConfig? config = s_getDatabaseTimeout?.Invoke();
			if (config == null || config.Mode != DatabaseTimeoutMode.Enforce || s_httpContextAccessor?.HttpContext == null)
			{
				return null;
			}
			return config.Timeout;
		}

		static BsonValue? GetComment()
		{
			if (!s_enabled)
			{
				return null;
			}

			try
			{
				return CreateComment();
			}
			catch (Exception ex) when (ex is ObjectDisposedException or NullReferenceException)
			{
				// Background work (e.g. fire-and-forget notification tasks) can outlive the request whose
				// ambient HttpContext it inherited. The context is then disposed or recycled by the server,
				// and any access to it throws. Such operations have no caller to attribute.
				return null;
			}
		}

		static BsonValue? CreateComment()
		{
			HttpContext? httpContext = s_httpContextAccessor?.HttpContext;
			if (httpContext == null)
			{
				return null;
			}

			string user = httpContext.User?.GetUser() ?? "anonymous";

			// Prefer the route template over the raw path: it keeps the cardinality of distinct comments
			// bounded (no ids), which the per-route operation aggregation depends on. The exact request is
			// recoverable through the trace id.
			string route = (httpContext.GetEndpoint() as RouteEndpoint)?.RoutePattern.RawText ?? httpContext.Request.Path.ToString();
			if (route.Length > 0 && route[0] != '/')
			{
				route = "/" + route;
			}
			if (route.Length > 120)
			{
				route = route.Substring(0, 120);
			}

			string comment = $"{user} via {httpContext.Request.Method} {route}";

			Activity? activity = Activity.Current;
			if (activity != null)
			{
				comment += $" (trace {activity.TraceId})";
			}
			return comment;
		}

		/// <summary>Stamps find options with the ambient request comment and time limit</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static FindOptions<TDocument, TProjection>? Stamp<TDocument, TProjection>(FindOptions<TDocument, TProjection>? options)
		{
			BsonValue? comment = GetComment();
			TimeSpan? maxTime = GetMaxTime();
			if (comment != null || maxTime != null)
			{
				options ??= new FindOptions<TDocument, TProjection>();
				options.Comment ??= comment;
				options.MaxTime ??= maxTime;
			}
			return options;
		}

		/// <summary>Stamps aggregate options with the ambient request comment and time limit</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static AggregateOptions? Stamp(AggregateOptions? options)
		{
			BsonValue? comment = GetComment();
			TimeSpan? maxTime = GetMaxTime();
			if (comment != null || maxTime != null)
			{
				options ??= new AggregateOptions();
				options.Comment ??= comment;
				options.MaxTime ??= maxTime;
			}
			return options;
		}

		/// <summary>Stamps count options with the ambient request comment and time limit</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static CountOptions? Stamp(CountOptions? options)
		{
			BsonValue? comment = GetComment();
			TimeSpan? maxTime = GetMaxTime();
			if (comment != null || maxTime != null)
			{
				options ??= new CountOptions();
				options.Comment ??= comment;
				options.MaxTime ??= maxTime;
			}
			return options;
		}

		/// <summary>Stamps delete options with the ambient request comment</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static DeleteOptions? Stamp(DeleteOptions? options)
		{
			BsonValue? comment = GetComment();
			if (comment != null)
			{
				options ??= new DeleteOptions();
				options.Comment ??= comment;
			}
			return options;
		}

		/// <summary>Stamps distinct options with the ambient request comment and time limit</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static DistinctOptions? Stamp(DistinctOptions? options)
		{
			BsonValue? comment = GetComment();
			TimeSpan? maxTime = GetMaxTime();
			if (comment != null || maxTime != null)
			{
				options ??= new DistinctOptions();
				options.Comment ??= comment;
				options.MaxTime ??= maxTime;
			}
			return options;
		}

		/// <summary>Stamps estimated document count options with the ambient request comment and time limit</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static EstimatedDocumentCountOptions? Stamp(EstimatedDocumentCountOptions? options)
		{
			BsonValue? comment = GetComment();
			TimeSpan? maxTime = GetMaxTime();
			if (comment != null || maxTime != null)
			{
				options ??= new EstimatedDocumentCountOptions();
				options.Comment ??= comment;
				options.MaxTime ??= maxTime;
			}
			return options;
		}

		/// <summary>Stamps find-and-delete options with the ambient request comment</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static FindOneAndDeleteOptions<TDocument, TProjection>? Stamp<TDocument, TProjection>(FindOneAndDeleteOptions<TDocument, TProjection>? options)
		{
			BsonValue? comment = GetComment();
			if (comment != null)
			{
				options ??= new FindOneAndDeleteOptions<TDocument, TProjection>();
				options.Comment ??= comment;
			}
			return options;
		}

		/// <summary>Stamps find-and-replace options with the ambient request comment</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static FindOneAndReplaceOptions<TDocument, TProjection>? Stamp<TDocument, TProjection>(FindOneAndReplaceOptions<TDocument, TProjection>? options)
		{
			BsonValue? comment = GetComment();
			if (comment != null)
			{
				options ??= new FindOneAndReplaceOptions<TDocument, TProjection>();
				options.Comment ??= comment;
			}
			return options;
		}

		/// <summary>Stamps find-and-update options with the ambient request comment</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static FindOneAndUpdateOptions<TDocument, TProjection>? Stamp<TDocument, TProjection>(FindOneAndUpdateOptions<TDocument, TProjection>? options)
		{
			BsonValue? comment = GetComment();
			if (comment != null)
			{
				options ??= new FindOneAndUpdateOptions<TDocument, TProjection>();
				options.Comment ??= comment;
			}
			return options;
		}

		/// <summary>Stamps insert options with the ambient request comment</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static InsertOneOptions? Stamp(InsertOneOptions? options)
		{
			BsonValue? comment = GetComment();
			if (comment != null)
			{
				options ??= new InsertOneOptions();
				options.Comment ??= comment;
			}
			return options;
		}

		/// <summary>Stamps insert-many options with the ambient request comment</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static InsertManyOptions? Stamp(InsertManyOptions? options)
		{
			BsonValue? comment = GetComment();
			if (comment != null)
			{
				options ??= new InsertManyOptions();
				options.Comment ??= comment;
			}
			return options;
		}

		/// <summary>Stamps bulk write options with the ambient request comment</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static BulkWriteOptions? Stamp(BulkWriteOptions? options)
		{
			BsonValue? comment = GetComment();
			if (comment != null)
			{
				options ??= new BulkWriteOptions();
				options.Comment ??= comment;
			}
			return options;
		}

		/// <summary>Stamps replace options with the ambient request comment</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static ReplaceOptions? Stamp(ReplaceOptions? options)
		{
			BsonValue? comment = GetComment();
			if (comment != null)
			{
				options ??= new ReplaceOptions();
				options.Comment ??= comment;
			}
			return options;
		}

		/// <summary>Stamps update options with the ambient request comment</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static UpdateOptions? Stamp(UpdateOptions? options)
		{
			BsonValue? comment = GetComment();
			if (comment != null)
			{
				options ??= new UpdateOptions();
				options.Comment ??= comment;
			}
			return options;
		}

		/// <summary>Stamps change stream options with the ambient request comment</summary>
		[return: NotNullIfNotNull(nameof(options))]
		public static ChangeStreamOptions? Stamp(ChangeStreamOptions? options)
		{
			BsonValue? comment = GetComment();
			if (comment != null)
			{
				options ??= new ChangeStreamOptions();
				options.Comment ??= comment;
			}
			return options;
		}
	}
	/// <summary>
	/// Wrap a IMongoCollection with trace scopes
	///
	/// Will capture the entire invocation of MongoDB calls, including serialization.
	/// The other command logging (not in this file) only deals with queries sent to the server at the protocol level.
	///
	/// Each operation also awaits the readiness task supplied by <see cref="HordeServer.Server.MongoService"/>. This
	/// does NOT gate on index creation in general - indexes are built in the background by MongoMaintenanceService - it is
	/// only a bounded wait for the collection's unique indexes to exist, and is already completed for collections
	/// without unique indexes. The task never faults; on timeout it completes and operations proceed un-gated.
	/// </summary>
	/// <typeparam name="T">A MongoDB document</typeparam>
	public class MongoTracingCollection<T> : IMongoCollection<T>
	{
		private readonly IMongoCollection<T> _collection;
		private readonly Task _readyTask;
		private readonly Tracer _tracer;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="collection">Collection to wrap with tracing</param>
		/// <param name="readyTask">Bounded wait for the collection's unique indexes; see class remarks</param>
		/// <param name="tracer">Tracer</param>
		public MongoTracingCollection(IMongoCollection<T> collection, Task readyTask, Tracer tracer)
		{
			_collection = collection;
			_readyTask = readyTask;
			_tracer = tracer;
		}

#pragma warning disable CS0618
		/// <inheritdoc />
		public IAsyncCursor<TResult> Aggregate<TResult>(PipelineDefinition<T, TResult> pipeline, AggregateOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.Aggregate(pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public IAsyncCursor<TResult> Aggregate<TResult>(IClientSessionHandle session, PipelineDefinition<T, TResult> pipeline, AggregateOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.Aggregate(session, pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IAsyncCursor<TResult>> AggregateAsync<TResult>(PipelineDefinition<T, TResult> pipeline, AggregateOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(AggregateAsync), _collection);
			return await _collection.AggregateAsync(pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IAsyncCursor<TResult>> AggregateAsync<TResult>(IClientSessionHandle session, PipelineDefinition<T, TResult> pipeline, AggregateOptions options = null!,
			CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(AggregateAsync), _collection);
			return await _collection.AggregateAsync(session, pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public void AggregateToCollection<TResult>(PipelineDefinition<T, TResult> pipeline, AggregateOptions? options = null, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			_collection.AggregateToCollection(pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public void AggregateToCollection<TResult>(IClientSessionHandle session, PipelineDefinition<T, TResult> pipeline, AggregateOptions? options = null, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			_collection.AggregateToCollection(session, pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task AggregateToCollectionAsync<TResult>(PipelineDefinition<T, TResult> pipeline, AggregateOptions? options = null, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(AggregateToCollectionAsync), _collection);
			await _collection.AggregateToCollectionAsync(pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task AggregateToCollectionAsync<TResult>(IClientSessionHandle session, PipelineDefinition<T, TResult> pipeline, AggregateOptions? options = null, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(AggregateToCollectionAsync), _collection);
			await _collection.AggregateToCollectionAsync(session, pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public BulkWriteResult<T> BulkWrite(IEnumerable<WriteModel<T>> requests, BulkWriteOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.BulkWrite(requests, options, cancellationToken);
		}

		/// <inheritdoc />
		public BulkWriteResult<T> BulkWrite(IClientSessionHandle session, IEnumerable<WriteModel<T>> requests, BulkWriteOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.BulkWrite(session, requests, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<BulkWriteResult<T>> BulkWriteAsync(IEnumerable<WriteModel<T>> requests, BulkWriteOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(BulkWriteAsync), _collection);
			return await _collection.BulkWriteAsync(requests, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<BulkWriteResult<T>> BulkWriteAsync(IClientSessionHandle session, IEnumerable<WriteModel<T>> requests, BulkWriteOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(BulkWriteAsync), _collection);
			return await _collection.BulkWriteAsync(session, requests, options, cancellationToken);
		}

		/// <inheritdoc />
		public long Count(FilterDefinition<T> filter, CountOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.Count(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public long Count(IClientSessionHandle session, FilterDefinition<T> filter, CountOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.Count(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<long> CountAsync(FilterDefinition<T> filter, CountOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(CountAsync), _collection);
			return await _collection.CountAsync(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<long> CountAsync(IClientSessionHandle session, FilterDefinition<T> filter, CountOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(CountAsync), _collection);
			return await _collection.CountAsync(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public long CountDocuments(FilterDefinition<T> filter, CountOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.CountDocuments(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public long CountDocuments(IClientSessionHandle session, FilterDefinition<T> filter, CountOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.CountDocuments(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<long> CountDocumentsAsync(FilterDefinition<T> filter, CountOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(CountDocumentsAsync), _collection, filter);
			return await _collection.CountDocumentsAsync(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<long> CountDocumentsAsync(IClientSessionHandle session, FilterDefinition<T> filter, CountOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(CountDocumentsAsync), _collection, filter);
			return await _collection.CountDocumentsAsync(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public DeleteResult DeleteMany(FilterDefinition<T> filter, CancellationToken cancellationToken = default)
		{
			_readyTask.Wait(cancellationToken);
			return _collection.DeleteMany(filter, MongoOperationComments.Stamp((DeleteOptions?)null), cancellationToken);
		}

		/// <inheritdoc />
		public DeleteResult DeleteMany(FilterDefinition<T> filter, DeleteOptions options, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.DeleteMany(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public DeleteResult DeleteMany(IClientSessionHandle session, FilterDefinition<T> filter, DeleteOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.DeleteMany(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<DeleteResult> DeleteManyAsync(FilterDefinition<T> filter, CancellationToken cancellationToken = default)
		{
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(DeleteManyAsync), _collection, filter);
			return await _collection.DeleteManyAsync(filter, MongoOperationComments.Stamp((DeleteOptions?)null), cancellationToken);
		}

		/// <inheritdoc />
		public async Task<DeleteResult> DeleteManyAsync(FilterDefinition<T> filter, DeleteOptions options, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(DeleteManyAsync), _collection, filter);
			return await _collection.DeleteManyAsync(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<DeleteResult> DeleteManyAsync(IClientSessionHandle session, FilterDefinition<T> filter, DeleteOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(DeleteManyAsync), _collection, filter);
			return await _collection.DeleteManyAsync(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public DeleteResult DeleteOne(FilterDefinition<T> filter, CancellationToken cancellationToken = default)
		{
			_readyTask.Wait(cancellationToken);
			return _collection.DeleteOne(filter, MongoOperationComments.Stamp((DeleteOptions?)null), cancellationToken);
		}

		/// <inheritdoc />
		public DeleteResult DeleteOne(FilterDefinition<T> filter, DeleteOptions options, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.DeleteOne(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public DeleteResult DeleteOne(IClientSessionHandle session, FilterDefinition<T> filter, DeleteOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.DeleteOne(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<DeleteResult> DeleteOneAsync(FilterDefinition<T> filter, CancellationToken cancellationToken = default)
		{
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(DeleteOneAsync), _collection, filter);
			return await _collection.DeleteOneAsync(filter, MongoOperationComments.Stamp((DeleteOptions?)null), cancellationToken);
		}

		/// <inheritdoc />
		public async Task<DeleteResult> DeleteOneAsync(FilterDefinition<T> filter, DeleteOptions options, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(DeleteOneAsync), _collection, filter);
			return await _collection.DeleteOneAsync(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<DeleteResult> DeleteOneAsync(IClientSessionHandle session, FilterDefinition<T> filter, DeleteOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(DeleteOneAsync), _collection, filter);
			return await _collection.DeleteOneAsync(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public IAsyncCursor<TField> Distinct<TField>(FieldDefinition<T, TField> field, FilterDefinition<T> filter, DistinctOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.Distinct(field, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public IAsyncCursor<TField> Distinct<TField>(IClientSessionHandle session, FieldDefinition<T, TField> field, FilterDefinition<T> filter, DistinctOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.Distinct(session, field, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IAsyncCursor<TField>> DistinctAsync<TField>(FieldDefinition<T, TField> field, FilterDefinition<T> filter, DistinctOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(DistinctAsync), _collection, filter);
			return await _collection.DistinctAsync(field, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IAsyncCursor<TField>> DistinctAsync<TField>(IClientSessionHandle session, FieldDefinition<T, TField> field, FilterDefinition<T> filter, DistinctOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(DistinctAsync), _collection, filter);
			return await _collection.DistinctAsync(session, field, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public IAsyncCursor<TItem> DistinctMany<TItem>(FieldDefinition<T, IEnumerable<TItem>> field, FilterDefinition<T> filter, DistinctOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.DistinctMany(field, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public IAsyncCursor<TItem> DistinctMany<TItem>(IClientSessionHandle session, FieldDefinition<T, IEnumerable<TItem>> field, FilterDefinition<T> filter, DistinctOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.DistinctMany(session, field, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IAsyncCursor<TItem>> DistinctManyAsync<TItem>(FieldDefinition<T, IEnumerable<TItem>> field, FilterDefinition<T> filter, DistinctOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(DistinctManyAsync), _collection, filter);
			return await _collection.DistinctManyAsync(field, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IAsyncCursor<TItem>> DistinctManyAsync<TItem>(IClientSessionHandle session, FieldDefinition<T, IEnumerable<TItem>> field, FilterDefinition<T> filter, DistinctOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(DistinctManyAsync), _collection, filter);
			return await _collection.DistinctManyAsync(session, field, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public long EstimatedDocumentCount(EstimatedDocumentCountOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.EstimatedDocumentCount(options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<long> EstimatedDocumentCountAsync(EstimatedDocumentCountOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(EstimatedDocumentCountAsync), _collection);
			return await _collection.EstimatedDocumentCountAsync(options, cancellationToken);
		}

		/// <inheritdoc />
		public IAsyncCursor<TProjection> FindSync<TProjection>(FilterDefinition<T> filter, FindOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.FindSync(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public IAsyncCursor<TProjection> FindSync<TProjection>(IClientSessionHandle session, FilterDefinition<T> filter, FindOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.FindSync(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IAsyncCursor<TProjection>> FindAsync<TProjection>(FilterDefinition<T> filter, FindOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(FindAsync), _collection, filter);
			return await _collection.FindAsync(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IAsyncCursor<TProjection>> FindAsync<TProjection>(IClientSessionHandle session, FilterDefinition<T> filter, FindOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(FindAsync), _collection, filter);
			return await _collection.FindAsync(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public TProjection FindOneAndDelete<TProjection>(FilterDefinition<T> filter, FindOneAndDeleteOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.FindOneAndDelete(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public TProjection FindOneAndDelete<TProjection>(IClientSessionHandle session, FilterDefinition<T> filter, FindOneAndDeleteOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.FindOneAndDelete(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<TProjection> FindOneAndDeleteAsync<TProjection>(FilterDefinition<T> filter, FindOneAndDeleteOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(FindOneAndDeleteAsync), _collection, filter);
			return await _collection.FindOneAndDeleteAsync(filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<TProjection> FindOneAndDeleteAsync<TProjection>(IClientSessionHandle session, FilterDefinition<T> filter, FindOneAndDeleteOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(FindOneAndDeleteAsync), _collection, filter);
			return await _collection.FindOneAndDeleteAsync(session, filter, options, cancellationToken);
		}

		/// <inheritdoc />
		public TProjection FindOneAndReplace<TProjection>(FilterDefinition<T> filter, T replacement, FindOneAndReplaceOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.FindOneAndReplace(filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public TProjection FindOneAndReplace<TProjection>(IClientSessionHandle session, FilterDefinition<T> filter, T replacement, FindOneAndReplaceOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.FindOneAndReplace(session, filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<TProjection> FindOneAndReplaceAsync<TProjection>(FilterDefinition<T> filter, T replacement, FindOneAndReplaceOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(FindOneAndReplaceAsync), _collection, filter, document: replacement);
			return await _collection.FindOneAndReplaceAsync(filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<TProjection> FindOneAndReplaceAsync<TProjection>(IClientSessionHandle session, FilterDefinition<T> filter, T replacement, FindOneAndReplaceOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(FindOneAndReplaceAsync), _collection, filter, document: replacement);
			return await _collection.FindOneAndReplaceAsync(session, filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public TProjection FindOneAndUpdate<TProjection>(FilterDefinition<T> filter, UpdateDefinition<T> update,
			FindOneAndUpdateOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.FindOneAndUpdate(filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public TProjection FindOneAndUpdate<TProjection>(IClientSessionHandle session, FilterDefinition<T> filter, UpdateDefinition<T> update, FindOneAndUpdateOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.FindOneAndUpdate(session, filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<TProjection> FindOneAndUpdateAsync<TProjection>(FilterDefinition<T> filter, UpdateDefinition<T> update, FindOneAndUpdateOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(FindOneAndUpdateAsync), _collection, filter, update);
			return await _collection.FindOneAndUpdateAsync(filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<TProjection> FindOneAndUpdateAsync<TProjection>(IClientSessionHandle session, FilterDefinition<T> filter, UpdateDefinition<T> update, FindOneAndUpdateOptions<T, TProjection> options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(FindOneAndUpdateAsync), _collection, filter, update);
			return await _collection.FindOneAndUpdateAsync(session, filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public void InsertOne(T document, InsertOneOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			_collection.InsertOne(document, options, cancellationToken);
		}

		/// <inheritdoc />
		public void InsertOne(IClientSessionHandle session, T document, InsertOneOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			_collection.InsertOne(session, document, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task InsertOneAsync(T document, CancellationToken cancellationToken)
		{
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(InsertOneAsync), _collection, document: document);
			await _collection.InsertOneAsync(document, MongoOperationComments.Stamp((InsertOneOptions?)null), cancellationToken);
		}

		/// <inheritdoc />
		public async Task InsertOneAsync(T document, InsertOneOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(InsertOneAsync), _collection, document: document);
			await _collection.InsertOneAsync(document, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task InsertOneAsync(IClientSessionHandle session, T document, InsertOneOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(InsertOneAsync), _collection, document: document);
			await _collection.InsertOneAsync(session, document, options, cancellationToken);
		}

		/// <inheritdoc />
		public void InsertMany(IEnumerable<T> documents, InsertManyOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			_collection.InsertMany(documents, options, cancellationToken);
		}

		/// <inheritdoc />
		public void InsertMany(IClientSessionHandle session, IEnumerable<T> documents, InsertManyOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			_collection.InsertMany(session, documents, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task InsertManyAsync(IEnumerable<T> documents, InsertManyOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(InsertManyAsync), _collection);
			await _collection.InsertManyAsync(documents, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task InsertManyAsync(IClientSessionHandle session, IEnumerable<T> documents, InsertManyOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(InsertManyAsync), _collection);
			await _collection.InsertManyAsync(session, documents, options, cancellationToken);
		}

		/// <inheritdoc />
		public IAsyncCursor<TResult> MapReduce<TResult>(BsonJavaScript map, BsonJavaScript reduce, MapReduceOptions<T, TResult> options = null!, CancellationToken cancellationToken = default)
		{
			_readyTask.Wait(cancellationToken);
			return _collection.MapReduce(map, reduce, options, cancellationToken);
		}

		/// <inheritdoc />
		public IAsyncCursor<TResult> MapReduce<TResult>(IClientSessionHandle session, BsonJavaScript map, BsonJavaScript reduce, MapReduceOptions<T, TResult> options = null!, CancellationToken cancellationToken = default)
		{
			_readyTask.Wait(cancellationToken);
			return _collection.MapReduce(session, map, reduce, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IAsyncCursor<TResult>> MapReduceAsync<TResult>(BsonJavaScript map, BsonJavaScript reduce, MapReduceOptions<T, TResult> options = null!, CancellationToken cancellationToken = default)
		{
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(MapReduceAsync), _collection);
			return await _collection.MapReduceAsync(map, reduce, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IAsyncCursor<TResult>> MapReduceAsync<TResult>(IClientSessionHandle session, BsonJavaScript map, BsonJavaScript reduce, MapReduceOptions<T, TResult> options = null!, CancellationToken cancellationToken = default)
		{
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(MapReduceAsync), _collection);
			return await _collection.MapReduceAsync(session, map, reduce, options, cancellationToken);
		}

		/// <inheritdoc />
		public IFilteredMongoCollection<TDerivedDocument> OfType<TDerivedDocument>() where TDerivedDocument : T
		{
			// Returns the raw filtered collection: operations on it are neither gated nor stamped. Wrapping
			// would need an IFilteredMongoCollection implementation; no Horde code calls this today.
			return _collection.OfType<TDerivedDocument>();
		}

		/// <inheritdoc />
		public ReplaceOneResult ReplaceOne(FilterDefinition<T> filter, T replacement, ReplaceOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.ReplaceOne(filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public ReplaceOneResult ReplaceOne(FilterDefinition<T> filter, T replacement, UpdateOptions options, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.ReplaceOne(filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public ReplaceOneResult ReplaceOne(IClientSessionHandle session, FilterDefinition<T> filter, T replacement, ReplaceOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.ReplaceOne(session, filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public ReplaceOneResult ReplaceOne(IClientSessionHandle session, FilterDefinition<T> filter, T replacement, UpdateOptions options, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.ReplaceOne(session, filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<ReplaceOneResult> ReplaceOneAsync(FilterDefinition<T> filter, T replacement, ReplaceOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(ReplaceOneAsync), _collection, filter, document: replacement);
			return await _collection.ReplaceOneAsync(filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<ReplaceOneResult> ReplaceOneAsync(FilterDefinition<T> filter, T replacement, UpdateOptions options, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(ReplaceOneAsync), _collection, filter, document: replacement);
			return await _collection.ReplaceOneAsync(filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<ReplaceOneResult> ReplaceOneAsync(IClientSessionHandle session, FilterDefinition<T> filter, T replacement, ReplaceOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(ReplaceOneAsync), _collection, filter, document: replacement);
			return await _collection.ReplaceOneAsync(session, filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<ReplaceOneResult> ReplaceOneAsync(IClientSessionHandle session, FilterDefinition<T> filter, T replacement, UpdateOptions options, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(ReplaceOneAsync), _collection, filter, document: replacement);
			return await _collection.ReplaceOneAsync(session, filter, replacement, options, cancellationToken);
		}

		/// <inheritdoc />
		public UpdateResult UpdateMany(FilterDefinition<T> filter, UpdateDefinition<T> update, UpdateOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.UpdateMany(filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public UpdateResult UpdateMany(IClientSessionHandle session, FilterDefinition<T> filter, UpdateDefinition<T> update, UpdateOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.UpdateMany(session, filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<UpdateResult> UpdateManyAsync(FilterDefinition<T> filter, UpdateDefinition<T> update, UpdateOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(UpdateManyAsync), _collection, filter, update);
			return await _collection.UpdateManyAsync(filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<UpdateResult> UpdateManyAsync(IClientSessionHandle session, FilterDefinition<T> filter, UpdateDefinition<T> update, UpdateOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(UpdateManyAsync), _collection);
			return await _collection.UpdateManyAsync(session, filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public UpdateResult UpdateOne(FilterDefinition<T> filter, UpdateDefinition<T> update, UpdateOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.UpdateOne(filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public UpdateResult UpdateOne(IClientSessionHandle session, FilterDefinition<T> filter, UpdateDefinition<T> update, UpdateOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.UpdateOne(session, filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<UpdateResult> UpdateOneAsync(FilterDefinition<T> filter, UpdateDefinition<T> update, UpdateOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(UpdateOneAsync), _collection, filter, update);
			return await _collection.UpdateOneAsync(filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<UpdateResult> UpdateOneAsync(IClientSessionHandle session, FilterDefinition<T> filter, UpdateDefinition<T> update, UpdateOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(UpdateOneAsync), _collection, filter, update);
			return await _collection.UpdateOneAsync(session, filter, update, options, cancellationToken);
		}

		/// <inheritdoc />
		public IChangeStreamCursor<TResult> Watch<TResult>(PipelineDefinition<ChangeStreamDocument<T>, TResult> pipeline, ChangeStreamOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.Watch(pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public IChangeStreamCursor<TResult> Watch<TResult>(IClientSessionHandle session, PipelineDefinition<ChangeStreamDocument<T>, TResult> pipeline, ChangeStreamOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			_readyTask.Wait(cancellationToken);
			return _collection.Watch(session, pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IChangeStreamCursor<TResult>> WatchAsync<TResult>(PipelineDefinition<ChangeStreamDocument<T>, TResult> pipeline, ChangeStreamOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(WatchAsync), _collection);
			return await _collection.WatchAsync(pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public async Task<IChangeStreamCursor<TResult>> WatchAsync<TResult>(IClientSessionHandle session, PipelineDefinition<ChangeStreamDocument<T>, TResult> pipeline, ChangeStreamOptions options = null!, CancellationToken cancellationToken = default)
		{
			options = MongoOperationComments.Stamp(options);
			await _readyTask.WaitAsync(cancellationToken);
			using TelemetrySpan span = _tracer.StartMongoDbSpan(nameof(WatchAsync), _collection);
			return await _collection.WatchAsync(session, pipeline, options, cancellationToken);
		}

		/// <inheritdoc />
		public IMongoCollection<T> WithReadConcern(ReadConcern readConcern)
		{
			return new MongoTracingCollection<T>(_collection.WithReadConcern(readConcern), _readyTask, _tracer);
		}

		/// <inheritdoc />
		public IMongoCollection<T> WithReadPreference(ReadPreference readPreference)
		{
			return new MongoTracingCollection<T>(_collection.WithReadPreference(readPreference), _readyTask, _tracer);
		}

		/// <inheritdoc />
		public IMongoCollection<T> WithWriteConcern(WriteConcern writeConcern)
		{
			return new MongoTracingCollection<T>(_collection.WithWriteConcern(writeConcern), _readyTask, _tracer);
		}
#pragma warning restore CS0618

		/// <inheritdoc />
		public CollectionNamespace CollectionNamespace => _collection.CollectionNamespace;

		/// <inheritdoc />
		public IMongoDatabase Database => _collection.Database;

		/// <inheritdoc />
		public IBsonSerializer<T> DocumentSerializer => _collection.DocumentSerializer;

		/// <inheritdoc />
		public IMongoIndexManager<T> Indexes => _collection.Indexes;

		/// <inheritdoc />
		public MongoCollectionSettings Settings => _collection.Settings;

		/// <inheritdoc />
		public IMongoSearchIndexManager SearchIndexes => _collection.SearchIndexes;
	}
}