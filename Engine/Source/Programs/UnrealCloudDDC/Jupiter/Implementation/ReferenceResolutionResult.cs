// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;

namespace Jupiter.Implementation
{
	public enum ReferenceResolutionKind
	{
		None,
		FoundBlob,
		MissingContentId,
		MissingBlob,
		MissingTraversalBlob
	}

	/// <summary>A found dependency or an expected miss. Only successful exhaustion establishes a complete traversal.</summary>
	public readonly struct ReferenceResolutionItem
	{
		private readonly ContentHash? _identifier;
		public ReferenceResolutionKind Kind { get; }
		public BlobId Blob => _identifier as BlobId ?? throw new InvalidOperationException("This item does not contain a blob identifier.");
		public ContentId ContentId => _identifier as ContentId ?? throw new InvalidOperationException("This item does not contain a content identifier.");

		private ReferenceResolutionItem(ReferenceResolutionKind kind, ContentHash identifier)
		{
			ArgumentNullException.ThrowIfNull(identifier);
			Kind = kind;
			_identifier = identifier;
		}

		public static ReferenceResolutionItem Found(BlobId blob) => new(ReferenceResolutionKind.FoundBlob, blob);
		public static ReferenceResolutionItem Missing(BlobId blob) => new(ReferenceResolutionKind.MissingBlob, blob);
		public static ReferenceResolutionItem Missing(ContentId contentId) => new(ReferenceResolutionKind.MissingContentId, contentId);
		public static ReferenceResolutionItem TraversalMissing(BlobId blob) => new(ReferenceResolutionKind.MissingTraversalBlob, blob);
	}

	/// <summary>Attachment metadata or an unavailable child whose descendants could not be traversed.</summary>
	public readonly struct AttachmentResolutionItem
	{
		private readonly Attachment? _attachment;
		private readonly BlobId? _missingBlob;
		public bool IsMissing => _missingBlob != null;
		public Attachment Attachment => _attachment ?? throw new InvalidOperationException("This item does not contain attachment metadata.");
		public BlobId MissingBlob => _missingBlob ?? throw new InvalidOperationException("This item does not contain a missing blob.");

		private AttachmentResolutionItem(Attachment? attachment, BlobId? missingBlob)
		{
			_attachment = attachment;
			_missingBlob = missingBlob;
		}

		public static AttachmentResolutionItem Found(Attachment attachment)
		{
			ArgumentNullException.ThrowIfNull(attachment);
			return new(attachment, null);
		}

		public static AttachmentResolutionItem Missing(BlobId blob)
		{
			ArgumentNullException.ThrowIfNull(blob);
			return new(null, blob);
		}
	}

	/// <summary>A completed resolution's missing dependencies, retaining traversal and validation provenance.</summary>
	public sealed class ReferenceResolutionSummary
	{
		public static ReferenceResolutionSummary Complete { get; } = new(Array.Empty<ContentId>(), Array.Empty<BlobId>(), Array.Empty<BlobId>());
		public IReadOnlyList<ContentId> MissingContentIds { get; }
		public IReadOnlyList<BlobId> MissingValidationBlobs { get; }
		public IReadOnlyList<BlobId> MissingTraversalBlobs { get; }
		public bool HasTraversalFailures => MissingTraversalBlobs.Count != 0;
		public bool IsComplete => MissingContentIds.Count == 0 && MissingValidationBlobs.Count == 0 && !HasTraversalFailures;

		// Keep the existing wire precedence: nested traversal, content IDs, then blob validation.
		public bool ReportsMissingContentIds => !HasTraversalFailures && MissingContentIds.Count != 0;
		public IReadOnlyList<BlobId> ReportedMissingBlobs => HasTraversalFailures ? MissingTraversalBlobs : MissingValidationBlobs;

		internal ReferenceResolutionSummary(ContentId[] missingContentIds, BlobId[] missingValidationBlobs, BlobId[] missingTraversalBlobs)
		{
			MissingContentIds = missingContentIds;
			MissingValidationBlobs = missingValidationBlobs;
			MissingTraversalBlobs = missingTraversalBlobs;
		}

		public RefWriteResult ToWriteResult() => IsComplete ? RefWriteResult.Complete : new RefWriteResult(
			ReportsMissingContentIds ? MissingContentIds.Cast<ContentHash>().ToArray() : ReportedMissingBlobs.Cast<ContentHash>().ToArray());

		public string DescribeMissing() => ReportsMissingContentIds
			? $"References missing: {string.Join(',', MissingContentIds)}"
			: $"References is missing these blobs: {string.Join(',', ReportedMissingBlobs)}";
	}

	/// <summary>A collected dependency list. Missing ref records are represented by null outside this result.</summary>
	public sealed class ReferenceResolutionResult
	{
		public IReadOnlyList<BlobId> Blobs { get; }
		public ReferenceResolutionSummary Summary { get; }

		public ReferenceResolutionResult(IReadOnlyList<BlobId> blobs, ReferenceResolutionSummary summary)
		{
			Blobs = blobs;
			Summary = summary;
		}
	}

	/// <summary>A completed write/finalize attempt. Needs hashes retain the upstream wire format without guessing their type.</summary>
	public sealed class RefWriteResult
	{
		public static RefWriteResult Complete { get; } = new(Array.Empty<ContentHash>());
		public ContentHash[] Needs { get; }
		public bool IsComplete => Needs.Length == 0;

		public RefWriteResult(ContentHash[] needs)
		{
			ArgumentNullException.ThrowIfNull(needs);
			Needs = needs;
		}
	}

	/// <summary>Single-consumer accumulation; allocate missing lists only on a miss.</summary>
	internal sealed class ReferenceResolutionCollector
	{
		private List<ContentId>? _contentIds;
		private List<BlobId>? _blobs;
		private List<BlobId>? _traversalBlobs;

		public void Add(ReferenceResolutionItem item)
		{
			switch (item.Kind)
			{
				case ReferenceResolutionKind.FoundBlob:
					break;
				case ReferenceResolutionKind.MissingContentId:
					(_contentIds ??= new()).Add(item.ContentId);
					break;
				case ReferenceResolutionKind.MissingBlob:
					(_blobs ??= new()).Add(item.Blob);
					break;
				case ReferenceResolutionKind.MissingTraversalBlob:
					(_traversalBlobs ??= new()).Add(item.Blob);
					break;
				default:
					throw new ArgumentException("Invalid resolution item.", nameof(item));
			}
		}

		public ReferenceResolutionSummary ToSummary() => _contentIds == null && _blobs == null && _traversalBlobs == null
			? ReferenceResolutionSummary.Complete
			: new(_contentIds?.ToArray() ?? Array.Empty<ContentId>(), _blobs?.ToArray() ?? Array.Empty<BlobId>(), _traversalBlobs?.ToArray() ?? Array.Empty<BlobId>());
	}

	public static class ReferenceResolverExtensions
	{
		public static async Task<ReferenceResolutionResult> ResolveReferencesToListAsync(this IReferenceResolver resolver, NamespaceId ns, CbObject cb, CancellationToken cancellationToken = default)
		{
			List<BlobId> blobs = new();
			ReferenceResolutionCollector collector = new();
			await foreach (ReferenceResolutionItem item in resolver.ResolveReferencesAsync(ns, cb, cancellationToken).WithCancellation(cancellationToken))
			{
				if (item.Kind == ReferenceResolutionKind.FoundBlob)
				{
					blobs.Add(item.Blob);
				}
				else
				{
					collector.Add(item);
				}
			}
			return new(blobs, collector.ToSummary());
		}

		public static async Task<ReferenceResolutionSummary> ValidateReferencesAsync(this IReferenceResolver resolver, NamespaceId ns, CbObject cb, CancellationToken cancellationToken = default)
		{
			ReferenceResolutionCollector collector = new();
			await foreach (ReferenceResolutionItem item in resolver.ResolveReferencesAsync(ns, cb, cancellationToken).WithCancellation(cancellationToken))
			{
				collector.Add(item);
			}
			return collector.ToSummary();
		}
	}
}
