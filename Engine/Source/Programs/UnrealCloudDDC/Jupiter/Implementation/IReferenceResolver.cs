// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.ComponentModel.DataAnnotations;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Utils;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.Implementation
{
	public abstract class Attachment
	{
		public abstract IoHash AsIoHash();
	}

	public class BlobAttachment : Attachment
	{
		public BlobId Identifier { get; }

		public BlobAttachment(BlobId blobIdentifier)
		{
			Identifier = blobIdentifier;
		}

		public override IoHash AsIoHash()
		{
			return Identifier.AsIoHash();
		}
	}

	public class ObjectAttachment : Attachment
	{
		public BlobId Identifier { get; }

		public ObjectAttachment(BlobId blobIdentifier)
		{
			Identifier = blobIdentifier;
		}

		public override IoHash AsIoHash()
		{
			return Identifier.AsIoHash();
		}
	}

	public class ContentIdAttachment : Attachment
	{
		public ContentId Identifier { get; }
		public BlobId[] ReferencedBlobs { get; }

		public ContentIdAttachment(ContentId contentId, BlobId[] referencedBlobs)
		{
			Identifier = contentId;
			ReferencedBlobs = referencedBlobs;
		}

		public override IoHash AsIoHash()
		{
			return Identifier.AsIoHash();
		}
	}

	public interface IReferenceResolver
	{
		/// <summary>Streams found blobs and expected misses. Exhaust the stream before deciding whether resolution is complete.</summary>
		IAsyncEnumerable<ReferenceResolutionItem> ResolveReferencesAsync(NamespaceId ns, CbObject cb, CancellationToken cancellationToken = default);

		/// <summary>Streams attachment metadata and missing traversal blobs; metadata does not guarantee blob availability.</summary>
		IAsyncEnumerable<AttachmentResolutionItem> GetAttachmentsAsync(NamespaceId ns, CbObject cb, CancellationToken cancellationToken);

		/// <summary>
		/// Resolve a blob id that might or might not be a content id into the blob it would reference
		/// </summary>
		/// <param name="ns">The namespace used</param>
		/// <param name="blobId">The blob id</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns></returns>
		Task<BlobId[]?> ResolveIdAsync(NamespaceId ns, BlobId  blobId, CancellationToken cancellationToken);
	}

	/// <summary>Selects an available representation from the candidate mappings held by a content-ID store.</summary>
	public interface IContentIdResolver
	{
		Task<BlobId[]?> ResolveAsync(NamespaceId ns, ContentId contentId, bool mustBeContentId = false, Func<BlobId, CancellationToken, Task<bool>>? blobExists = null, CancellationToken cancellationToken = default);
	}

	public class ContentIdResolver : IContentIdResolver
	{
		private readonly IContentIdStore _store;
		private readonly IBlobService _blobs;

		public ContentIdResolver(IContentIdStore store, IBlobService blobs)
		{
			_store = store;
			_blobs = blobs;
		}

		public async Task<BlobId[]?> ResolveAsync(NamespaceId ns, ContentId contentId, bool mustBeContentId = false, Func<BlobId, CancellationToken, Task<bool>>? blobExists = null, CancellationToken cancellationToken = default)
		{
			cancellationToken.ThrowIfCancellationRequested();
			blobExists ??= (blob, token) => _blobs.ExistsAsync(ns, blob, cancellationToken: token);
			BlobId raw = contentId.AsBlobIdentifier();
			ContentIdMapping[] candidates;
			try
			{
				candidates = await _store.GetContentIdMappingsAsync(ns, contentId, cancellationToken).ToArrayAsync(cancellationToken);
			}
			catch (ContentIdStoreUnavailableException) when (!mustBeContentId)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (await blobExists(raw, cancellationToken))
				{
					return [raw];
				}
				throw;
			}
			ContentIdMapping? selected = await SelectMappingAsync(candidates, blobExists, cancellationToken);
			if (selected != null)
			{
				selected.OnResolved?.Invoke();
				return selected.ReferencedBlobs;
			}
			return !mustBeContentId && await blobExists(raw, cancellationToken) ? [raw] : null;
		}

		internal static async Task<ContentIdMapping?> SelectMappingAsync(IEnumerable<ContentIdMapping> candidates, Func<BlobId, CancellationToken, Task<bool>> blobExists, CancellationToken cancellationToken)
		{
			foreach (ContentIdMapping candidate in candidates.OrderBy(mapping => mapping.Weight))
			{
				cancellationToken.ThrowIfCancellationRequested();
				bool available = candidate.ReferencedBlobs.Length != 0;
				foreach (BlobId blob in candidate.ReferencedBlobs)
				{
					if (!await blobExists(blob, cancellationToken))
					{
						available = false;
						break;
					}
				}
				if (available)
				{
					return candidate;
				}
			}
			return null;
		}
	}

	public class ReferenceResolver : IReferenceResolver
	{
		private readonly IBlobService _blobStore;
		private readonly IContentIdResolver _contentIdResolver;
		private readonly IOptionsMonitor<ReferenceResolverSettings> _settings;
		private readonly Tracer _tracer;

		public ReferenceResolver(IBlobService blobStore, IContentIdResolver contentIdResolver, IOptionsMonitor<ReferenceResolverSettings> settings, Tracer tracer)
		{
			_blobStore = blobStore;
			_contentIdResolver = contentIdResolver;
			_settings = settings;
			_tracer = tracer;
		}

		public async IAsyncEnumerable<AttachmentResolutionItem> GetAttachmentsAsync(NamespaceId ns, CbObject cb, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			IAsyncEnumerable<AttachmentReadResult> results = GetAttachmentsAsync(ns, cb, _settings.CurrentValue, null, cancellationToken);
			await foreach (AttachmentReadResult result in results.WithCancellation(cancellationToken))
			{
				yield return AttachmentResolutionItem.Found(result.Attachment);
				if (result.MissingBlob != null)
				{
					yield return AttachmentResolutionItem.Missing(result.MissingBlob);
				}
			}
		}

		public async Task<BlobId[]?> ResolveIdAsync(NamespaceId ns, BlobId blobId, CancellationToken cancellationToken)
		{
			try
			{
				(ContentId _, BlobId[]? resolvedBlobs) = await ResolveContentIdAsync(ns, ContentId.FromBlobIdentifier(blobId), cancellationToken);
				bool wasContentId = !(resolvedBlobs is { Length: 1 } && resolvedBlobs[0].Equals(blobId));
				return wasContentId ? resolvedBlobs : new[] { blobId };
			}
			catch (BlobNotFoundException)
			{
				return null;
			}
		}

		// Each context belongs to one namespace and one enumeration; no state flows into storage services or callers.
		private sealed class ResolutionContext : IDisposable
		{
			private readonly NamespaceId _namespace;
			private readonly IBlobService _blobs;
			private readonly IContentIdResolver _contentIds;
			private readonly ConcurrentDictionary<BlobId, Lazy<Task<bool>>> _blobChecks = new();
			private readonly ConcurrentDictionary<ContentId, Lazy<Task<BlobId[]?>>> _contentIdLookups = new();

			public SemaphoreSlim ValidationGate { get; }

			public ResolutionContext(NamespaceId ns, IBlobService blobs, IContentIdResolver contentIds, int maxConcurrentBlobChecks)
			{
				_namespace = ns;
				_blobs = blobs;
				_contentIds = contentIds;
				ValidationGate = new(maxConcurrentBlobChecks, maxConcurrentBlobChecks);
			}

			public async Task<bool> BlobExistsAsync(BlobId blob, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				Lazy<Task<bool>> check = _blobChecks.GetOrAdd(blob, key => new(() => ReadBlobExistsAsync(key, cancellationToken)));
				return await check.Value;
			}

			private async Task<bool> ReadBlobExistsAsync(BlobId blob, CancellationToken cancellationToken)
			{
				bool exists = false;
				try
				{
					await ValidationGate.WaitAsync(cancellationToken);
					try
					{
						exists = await _blobs.ExistsAsync(_namespace, blob, cancellationToken: cancellationToken);
					}
					finally
					{
						ValidationGate.Release();
					}
					return exists;
				}
				finally
				{
					// A later lookup can observe an uploaded/repaired blob or retry a transient failure.
					if (!exists)
					{
						_blobChecks.TryRemove(blob, out _);
					}
				}
			}

			public async Task<BlobId[]?> ResolveContentIdAsync(ContentId contentId, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				Lazy<Task<BlobId[]?>> lookup = _contentIdLookups.GetOrAdd(contentId, key => new(() => ReadContentIdAsync(key, cancellationToken)));
				return await lookup.Value;
			}

			private async Task<BlobId[]?> ReadContentIdAsync(ContentId contentId, CancellationToken cancellationToken)
			{
				BlobId[]? blobs = null;
				try
				{
					blobs = await _contentIds.ResolveAsync(_namespace, contentId, blobExists: BlobExistsAsync, cancellationToken: cancellationToken);
					return blobs;
				}
				finally
				{
					if (blobs == null)
					{
						_contentIdLookups.TryRemove(contentId, out _);
					}
				}
			}

			public void Dispose() => ValidationGate.Dispose();
		}

		private readonly record struct AttachmentReadResult(Attachment Attachment, CbObject? Child, BlobId? MissingBlob, bool AllBlobsExist = true);

		private IAsyncEnumerable<AttachmentReadResult> GetAttachmentsAsync(NamespaceId ns, CbObject cb, ReferenceResolverSettings settings, ResolutionContext? context, CancellationToken cancellationToken)
		{
			return settings.UseV2ReferenceResolving
				? GetAttachmentsV2Async(ns, cb, settings, context, cancellationToken)
				: GetAttachmentsOldAsync(ns, cb, context, cancellationToken);
		}

		private async ValueTask<AttachmentReadResult> ReadAndValidateAttachmentAsync(NamespaceId ns, CbField field, ResolutionContext? context, CancellationToken cancellationToken)
		{
			AttachmentReadResult result = await ReadAttachmentAsync(ns, field, context, cancellationToken);
			if (context == null)
			{
				return result;
			}

			bool exists = result.Attachment switch
			{
				BlobAttachment blob => await context.BlobExistsAsync(blob.Identifier, cancellationToken),
				ObjectAttachment obj => await context.BlobExistsAsync(obj.Identifier, cancellationToken),
				ContentIdAttachment contentId => await CheckContentIdExistsAsync(context, contentId, cancellationToken),
				_ => throw new NotSupportedException($"Unknown attachment type {result.Attachment.GetType()}")
			};
			return result with { AllBlobsExist = exists };
		}

		private async ValueTask<AttachmentReadResult> ReadAttachmentAsync(NamespaceId ns, CbField field, ResolutionContext? context, CancellationToken cancellationToken)
		{
			IoHash hash = field.AsAttachment();
			BlobId blob = BlobId.FromIoHash(hash);
			if (field.IsBinaryAttachment())
			{
				ContentId contentId = ContentId.FromIoHash(hash);
				BlobId[]? resolvedBlobs;
				try
				{
					using TelemetrySpan scope = StartContentIdSpan(contentId);
					resolvedBlobs = context == null
						? await _contentIdResolver.ResolveAsync(ns, contentId, cancellationToken: cancellationToken)
						: await context.ResolveContentIdAsync(contentId, cancellationToken);
				}
				catch (InvalidContentIdException)
				{
					resolvedBlobs = null;
				}
				catch (BlobNotFoundException e)
				{
					return new(new BlobAttachment(blob), null, e.Blob);
				}
				bool wasContentId = resolvedBlobs != null && !(resolvedBlobs is { Length: 1 } && resolvedBlobs[0].Equals(blob));
				Attachment attachment = wasContentId ? new ContentIdAttachment(contentId, resolvedBlobs!) : new BlobAttachment(blob);
				return new(attachment, null, null);
			}
			if (field.IsObjectAttachment())
			{
				ObjectAttachment attachment = new(blob);
				try
				{
					return new(attachment, await ParseCompactBinaryAttachmentAsync(ns, blob, cancellationToken), null);
				}
				catch (BlobNotFoundException e)
				{
					return new(attachment, null, e.Blob);
				}
			}
			throw new NotImplementedException($"Unknown attachment type for field {field}");
		}

		private async IAsyncEnumerable<AttachmentReadResult> GetAttachmentsV2Async(NamespaceId ns, CbObject cb, ReferenceResolverSettings settings, ResolutionContext? context, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			Queue<CbObject> objectsToVisit = new();
			objectsToVisit.Enqueue(cb);
			while (objectsToVisit.TryDequeue(out CbObject? parent))
			{
				cancellationToken.ThrowIfCancellationRequested();
				List<CbField> fields = new();
				parent.IterateAttachments(field => fields.Add(field));
				foreach (CbField[] chunk in fields.Chunk(settings.ChunkSize))
				{
					AttachmentReadResult[] results = new AttachmentReadResult[chunk.Length];
					ParallelOptions options = new()
					{
						CancellationToken = cancellationToken,
						MaxDegreeOfParallelism = context == null ? Environment.ProcessorCount : settings.MaxConcurrentBlobChecks
					};
					await Parallel.ForEachAsync(Enumerable.Range(0, chunk.Length), options, async (index, token) =>
					{
						results[index] = await ReadAndValidateAttachmentAsync(ns, chunk[index], context, token);
					});
					// Merge children only on the enumeration thread, after all chunk workers have completed.
					foreach (AttachmentReadResult result in results)
					{
						if (result.Child != null)
						{
							objectsToVisit.Enqueue(result.Child);
						}
						yield return result;
					}
				}
			}
		}

		private async IAsyncEnumerable<AttachmentReadResult> GetAttachmentsOldAsync(NamespaceId ns, CbObject cb, ResolutionContext? context, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			using CancellationTokenSource pendingCancellation = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			CancellationToken token = pendingCancellation.Token;
			Queue<CbObject> objectsToVisit = new();
			objectsToVisit.Enqueue(cb);
			List<Task<AttachmentReadResult>> pending = new();
			const int MaxParallelAttachmentTasks = 64;
			try
			{
				while (objectsToVisit.Count != 0 || pending.Count != 0)
				{
					token.ThrowIfCancellationRequested();
					if (objectsToVisit.TryDequeue(out CbObject? parent))
					{
						List<CbField> fields = new();
						parent.IterateAttachments(field => fields.Add(field));
						foreach (CbField field in fields)
						{
							ValueTask<AttachmentReadResult> read = ReadAndValidateAttachmentAsync(ns, field, context, token);
							if (read.IsCompletedSuccessfully)
							{
								AttachmentReadResult result = await read;
								if (result.Child != null)
								{
									objectsToVisit.Enqueue(result.Child);
								}
								yield return result;
							}
							else
							{
								pending.Add(read.AsTask());
							}
							if (pending.Count >= MaxParallelAttachmentTasks)
							{
								Task<AttachmentReadResult> finished = pending.Find(static task => task.IsCompleted) ?? await Task.WhenAny(pending);
								AttachmentReadResult result = await finished;
								pending.Remove(finished);
								if (result.Child != null)
								{
									objectsToVisit.Enqueue(result.Child);
								}
								yield return result;
							}
						}
					}
					if (pending.Count != 0)
					{
						Task<AttachmentReadResult> finished = pending.Find(static task => task.IsCompleted) ?? await Task.WhenAny(pending);
						AttachmentReadResult result = await finished;
						pending.Remove(finished);
						if (result.Child != null)
						{
							objectsToVisit.Enqueue(result.Child);
						}
						yield return result;
					}
				}
			}
			finally
			{
				// Early disposal must cancel and observe every started read before releasing traversal state.
				await pendingCancellation.CancelAsync();
				try
				{
					await Task.WhenAll(pending);
				}
				catch (OperationCanceledException) when (pendingCancellation.IsCancellationRequested)
				{
					// Cancellation initiated by disposal is expected. Faulted reads still propagate.
				}
			}
		}

		public async IAsyncEnumerable<ReferenceResolutionItem> ResolveReferencesAsync(NamespaceId ns, CbObject cb, [EnumeratorCancellation] CancellationToken cancellationToken = default)
		{
			ReferenceResolverSettings settings = _settings.CurrentValue;
			// Traversal drains its workers before this gate is disposed, including on early disposal.
			using ResolutionContext context = new(ns, _blobStore, _contentIdResolver, settings.MaxConcurrentBlobChecks);
			await foreach (AttachmentReadResult result in GetAttachmentsAsync(ns, cb, settings, context, cancellationToken))
			{
				switch (result.Attachment)
				{
					case BlobAttachment blob:
						yield return result.AllBlobsExist ? ReferenceResolutionItem.Found(blob.Identifier) : ReferenceResolutionItem.Missing(blob.Identifier);
						break;
					case ObjectAttachment obj:
						yield return result.AllBlobsExist ? ReferenceResolutionItem.Found(obj.Identifier) : ReferenceResolutionItem.Missing(obj.Identifier);
						break;
					case ContentIdAttachment contentId:
						if (result.AllBlobsExist)
						{
							foreach (BlobId blob in contentId.ReferencedBlobs)
							{
								yield return ReferenceResolutionItem.Found(blob);
							}
						}
						else
						{
							yield return ReferenceResolutionItem.Missing(contentId.Identifier);
						}
						break;
					default:
						throw new NotSupportedException($"Unknown attachment type {result.Attachment.GetType()}");
				}
				if (result.MissingBlob != null)
				{
					yield return ReferenceResolutionItem.TraversalMissing(result.MissingBlob);
				}
			}
		}

		private static async Task<bool> CheckContentIdExistsAsync(ResolutionContext context, ContentIdAttachment contentIdAttachment, CancellationToken cancellationToken)
		{
			// Keep each mapping atomic and check its chunks sequentially.
			foreach (BlobId blob in contentIdAttachment.ReferencedBlobs)
			{
				if (!await context.BlobExistsAsync(blob, cancellationToken))
				{
					return false;
				}
			}
			return true;
		}

		private async Task<CbObject> ParseCompactBinaryAttachmentAsync(NamespaceId ns, BlobId blobIdentifier, CancellationToken cancellationToken)
		{
			await using BlobContents contents = await _blobStore.GetObjectAsync(ns, blobIdentifier, cancellationToken: cancellationToken);
			byte[] data = await contents.Stream.ToByteArrayAsync(cancellationToken);
			CbObject childBinaryObject = new CbObject(data);

			return childBinaryObject;
		}

		private async Task<(ContentId, BlobId[]?)> ResolveContentIdAsync(NamespaceId ns, ContentId contentId, CancellationToken cancellationToken)
		{
			using TelemetrySpan scope = StartContentIdSpan(contentId);
			BlobId[]? resolvedBlobs = await _contentIdResolver.ResolveAsync(ns, contentId, cancellationToken: cancellationToken);
			return (contentId, resolvedBlobs);
		}

		private TelemetrySpan StartContentIdSpan(ContentId contentId) => _tracer.StartActiveSpan("ReferenceResolver.ResolveContentId")
			.SetAttribute("operation.name", "ReferenceResolver.ResolveContentId")
			.SetAttribute("resource.name", contentId.ToString());

	}

	public class ReferenceResolverSettings
	{
		public bool UseV2ReferenceResolving { get; set; } = true;
		public int ChunkSize { get; set; } = 64;

		/// <summary>Maximum concurrent blob availability checks, including candidate selection, within one reference resolution.</summary>
		[Range(1, int.MaxValue)]
		public int MaxConcurrentBlobChecks { get; set; } = 8;
	}
}
