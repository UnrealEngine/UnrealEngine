// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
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

	public class ReferenceResolver : IReferenceResolver
	{
		private readonly IBlobService _blobStore;
		private readonly IContentIdStore _contentIdStore;
		private readonly IOptionsMonitor<ReferenceResolverSettings> _settings;
		private readonly Tracer _tracer;

		public ReferenceResolver(IBlobService blobStore, IContentIdStore contentIdStore, IOptionsMonitor<ReferenceResolverSettings> settings, Tracer tracer)
		{
			_blobStore = blobStore;
			_contentIdStore = contentIdStore;
			_settings = settings;
			_tracer = tracer;
		}

		public async IAsyncEnumerable<AttachmentResolutionItem> GetAttachmentsAsync(NamespaceId ns, CbObject cb, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			IAsyncEnumerable<AttachmentReadResult> results = _settings.CurrentValue.UseV2ReferenceResolving
				? GetAttachmentsV2Async(ns, cb, cancellationToken)
				: GetAttachmentsOldAsync(ns, cb, cancellationToken);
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

		private readonly record struct AttachmentReadResult(Attachment Attachment, CbObject? Child, BlobId? MissingBlob);

		private async ValueTask<AttachmentReadResult> ReadAttachmentAsync(NamespaceId ns, CbField field, CancellationToken cancellationToken)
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
					resolvedBlobs = await _contentIdStore.ResolveAsync(ns, contentId, cancellationToken: cancellationToken);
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

		private async IAsyncEnumerable<AttachmentReadResult> GetAttachmentsV2Async(NamespaceId ns, CbObject cb, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			Queue<CbObject> objectsToVisit = new();
			objectsToVisit.Enqueue(cb);
			while (objectsToVisit.TryDequeue(out CbObject? parent))
			{
				cancellationToken.ThrowIfCancellationRequested();
				List<CbField> fields = new();
				parent.IterateAttachments(field => fields.Add(field));
				foreach (CbField[] chunk in fields.Chunk(_settings.CurrentValue.ChunkSize))
				{
					AttachmentReadResult[] results = new AttachmentReadResult[chunk.Length];
					await Parallel.ForEachAsync(Enumerable.Range(0, chunk.Length), cancellationToken, async (index, token) =>
					{
						results[index] = await ReadAttachmentAsync(ns, chunk[index], token);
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

		private async IAsyncEnumerable<AttachmentReadResult> GetAttachmentsOldAsync(NamespaceId ns, CbObject cb, [EnumeratorCancellation] CancellationToken cancellationToken)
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
							ValueTask<AttachmentReadResult> read = ReadAttachmentAsync(ns, field, token);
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
			// Resolve all the attachments
			await foreach (AttachmentResolutionItem item in GetAttachmentsAsync(ns, cb, cancellationToken))
			{
				if (item.IsMissing)
				{
					yield return ReferenceResolutionItem.TraversalMissing(item.MissingBlob);
					continue;
				}
				Attachment attachment = item.Attachment;
				if (attachment is BlobAttachment blobAttachment)
				{
					(BlobId blob, bool exists) = await CheckBlobExistsAsync(ns, blobAttachment.Identifier, cancellationToken);
					if (exists)
					{
						yield return ReferenceResolutionItem.Found(blob);
					}
					else
					{
						yield return ReferenceResolutionItem.Missing(blob);
					}
				}
				else if (attachment is ContentIdAttachment contentIdAttachment)
				{
					// If we find a content id we resolve that into the actual blobs it references
					(ContentIdAttachment _, bool exists) = await CheckContentIdExistsAsync(ns, contentIdAttachment, cancellationToken);

					if (!exists)
					{
						yield return ReferenceResolutionItem.Missing(contentIdAttachment.Identifier);
						continue;
					}

					foreach (BlobId b in contentIdAttachment.ReferencedBlobs)
					{
						yield return ReferenceResolutionItem.Found(b);
					}
				}
				else if (attachment is ObjectAttachment objectAttachment)
				{
					// a object just references the same blob, traversing the object attachment is done in GetAttachments
					(BlobId blob, bool exists) = await CheckBlobExistsAsync(ns, objectAttachment.Identifier, cancellationToken);
					if (exists)
					{
						yield return ReferenceResolutionItem.Found(blob);
					}
					else
					{
						yield return ReferenceResolutionItem.Missing(blob);
					}
				}
				else
				{
					throw new NotSupportedException($"Unknown attachment type {attachment.GetType()}");
				}
			}
		}

		private async Task<(ContentIdAttachment, bool)> CheckContentIdExistsAsync(NamespaceId ns, ContentIdAttachment contentIdAttachment, CancellationToken cancellationToken)
		{
			bool allBlobsExist = true;
			foreach (BlobId b in contentIdAttachment.ReferencedBlobs)
			{
				(BlobId _, bool exists) = await CheckBlobExistsAsync(ns, b, cancellationToken);

				if (!exists)
				{
					allBlobsExist = false;
					break;
				}
			}

			return (contentIdAttachment, allBlobsExist);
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
			BlobId[]? resolvedBlobs = await _contentIdStore.ResolveAsync(ns, contentId, cancellationToken: cancellationToken);
			return (contentId, resolvedBlobs);
		}

		private TelemetrySpan StartContentIdSpan(ContentId contentId) => _tracer.StartActiveSpan("ReferenceResolver.ResolveContentId")
			.SetAttribute("operation.name", "ReferenceResolver.ResolveContentId")
			.SetAttribute("resource.name", contentId.ToString());

		private async Task<(BlobId, bool)> CheckBlobExistsAsync(NamespaceId ns, BlobId blob, CancellationToken cancellationToken)
		{
			return (blob, await _blobStore.ExistsAsync(ns, blob, cancellationToken: cancellationToken));
		}
	}

	public class ReferenceResolverSettings
	{
		public bool UseV2ReferenceResolving { get; set; } = true;
		public int ChunkSize { get; set; } = 64;
	}
}
