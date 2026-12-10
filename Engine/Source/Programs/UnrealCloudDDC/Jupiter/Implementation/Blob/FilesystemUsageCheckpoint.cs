// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Buffers.Binary;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Force.Crc32;
using Jupiter.Common;

namespace Jupiter.Implementation
{
	/// <summary>Bounded metadata serialization; the filesystem store selects all paths and owns recovery.</summary>
	internal static class FilesystemUsageCheckpoint
	{
		private const int FormatVersion = 1;
		private const int MaximumSize = 2 * 1024 * 1024;

		internal static string Filename(NamespaceId ns)
		{
			string name = ns.ToString();
			if (name.Length == 0 || name is "." or ".." || name.Contains('/', StringComparison.Ordinal) || name.Contains('\\', StringComparison.Ordinal) || name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
			{
				throw new InvalidDataException("Invalid checkpoint namespace.");
			}
			return name + ".bin";
		}

		internal static async Task<(NamespaceId Namespace, FilesystemUsageSnapshot Snapshot, long Timestamp)> ReadAsync(string path, Guid identity, CancellationToken cancellationToken)
		{
			await using FileStream stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 4096, FileOptions.Asynchronous | FileOptions.SequentialScan);
			if (stream.Length < 50 || stream.Length > MaximumSize)
			{
				throw new InvalidDataException("Invalid filesystem usage checkpoint length.");
			}
			int length = (int)stream.Length;
			byte[] data = ArrayPool<byte>.Shared.Rent(length);
			try
			{
				await stream.ReadExactlyAsync(data.AsMemory(0, length), cancellationToken);
				return Decode(path, identity, data, length);
			}
			finally
			{
				ArrayPool<byte>.Shared.Return(data);
			}
		}

		private static (NamespaceId Namespace, FilesystemUsageSnapshot Snapshot, long Timestamp) Decode(string path, Guid identity, byte[] data, int length)
		{
			int payloadLength = length - sizeof(uint);
			if (Crc32Algorithm.Compute(data, 0, payloadLength) != BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(payloadLength)))
			{
				throw new InvalidDataException("Filesystem usage checkpoint checksum mismatch.");
			}
			using MemoryStream payload = new MemoryStream(data, 0, payloadLength, writable: false);
			using BinaryReader reader = new BinaryReader(payload, Encoding.UTF8);
			int version = reader.ReadInt32();
			if (version != FormatVersion || new Guid(reader.ReadBytes(16)) != identity)
			{
				throw new InvalidDataException("Filesystem usage checkpoint format or cache identity mismatch.");
			}
			int nameLength = reader.ReadUInt16();
			if (nameLength == 0 || nameLength > 1024)
			{
				throw new InvalidDataException("Invalid checkpoint namespace length.");
			}
			NamespaceId ns = new NamespaceId(Encoding.UTF8.GetString(reader.ReadBytes(nameLength)));
			if (!String.Equals(Path.GetFileName(path), Filename(ns), StringComparison.Ordinal))
			{
				throw new InvalidDataException("Checkpoint namespace does not match its filename.");
			}
			long timestamp = reader.ReadInt64();
			int nextLeaf = reader.ReadInt32();
			long lastReconciliation = reader.ReadInt64();
			if (timestamp <= 0 || timestamp > DateTime.MaxValue.Ticks || nextLeaf < 0 || nextLeaf >= FilesystemUsageTracker.LeafCount || lastReconciliation < 0 || lastReconciliation > DateTime.MaxValue.Ticks)
			{
				throw new InvalidDataException("Invalid checkpoint progress.");
			}
			FilesystemUsageSnapshot? snapshot = null;
			try
			{
				snapshot = new FilesystemUsageSnapshot { NextLeaf = nextLeaf, LastReconciliationTicks = lastReconciliation };
				ReadCompact(reader, snapshot);
				if (payload.Position != payloadLength)
				{
					throw new InvalidDataException("Unexpected checkpoint trailing data.");
				}
				_ = snapshot.CalculateTotals();
				FilesystemUsageSnapshot result = snapshot;
				snapshot = null;
				return (ns, result, timestamp);
			}
			finally
			{
				snapshot?.Dispose();
			}
		}

		private static void ReadCompact(BinaryReader reader, FilesystemUsageSnapshot snapshot)
		{
			byte coverage = reader.ReadByte();
			if (coverage == 1)
			{
				Array.Fill(snapshot.MeasuredLeaves, -1L);
			}
			else if (coverage == 2)
			{
				ReadCoverageWords(reader, snapshot);
			}
			else if (coverage != 0)
			{
				throw new InvalidDataException("Invalid checkpoint coverage encoding.");
			}
			int pageCount = reader.ReadUInt16();
			if (pageCount > FilesystemUsageSnapshot.PageCount)
			{
				throw new InvalidDataException("Invalid checkpoint page count.");
			}
			int previousPage = -1;
			for (int index = 0; index < pageCount; index++)
			{
				int page = reader.ReadByte();
				if (page <= previousPage)
				{
					throw new InvalidDataException("Invalid checkpoint page order.");
				}
				previousPage = page;
				FilesystemLeafUsage[] entries = snapshot.RentPage(page);
				ReadEntries(reader, entries, churn: false);
				ReadEntries(reader, entries, churn: true);
			}
		}

		private static void ReadCoverageWords(BinaryReader reader, FilesystemUsageSnapshot snapshot)
		{
			for (int word = 0; word < snapshot.MeasuredLeaves.Length; word++)
			{
				snapshot.MeasuredLeaves[word] = reader.ReadInt64();
			}
		}

		private static void ReadEntries(BinaryReader reader, FilesystemLeafUsage[] entries, bool churn)
		{
			int count = reader.ReadUInt16();
			if (count > FilesystemUsageSnapshot.PageSize)
			{
				throw new InvalidDataException("Invalid checkpoint entry count.");
			}
			int previousOffset = -1;
			for (int entry = 0; entry < count; entry++)
			{
				int offset = reader.ReadByte();
				long encoded = reader.Read7BitEncodedInt64();
				if (offset <= previousOffset || (churn && encoded < 0))
				{
					throw new InvalidDataException("Invalid checkpoint leaf entry.");
				}
				previousOffset = offset;
				if (churn)
				{
					entries[offset].ScanChurn = encoded;
				}
				else
				{
					entries[offset].Bytes = (long)((ulong)encoded >> 1) ^ -(encoded & 1);
				}
			}
		}

		internal static async Task WriteAsync(string path, Guid identity, NamespaceId ns, FilesystemUsageSnapshot snapshot, long timestamp, CancellationToken cancellationToken)
		{
			byte[] data = ArrayPool<byte>.Shared.Rent(MaximumSize);
			string temporaryPath = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
			try
			{
				cancellationToken.ThrowIfCancellationRequested();
				int length = Encode(data, identity, ns, snapshot, timestamp);
				await using (FileStream stream = new FileStream(temporaryPath, FileMode.CreateNew, FileAccess.Write, FileShare.None, 4096, FileOptions.Asynchronous | FileOptions.WriteThrough))
				{
					await stream.WriteAsync(data.AsMemory(0, length), cancellationToken);
					await stream.FlushAsync(cancellationToken);
				}
				cancellationToken.ThrowIfCancellationRequested();
				File.Move(temporaryPath, path, overwrite: true);
			}
			finally
			{
				ArrayPool<byte>.Shared.Return(data);
				TryDeleteTemporaryFile(temporaryPath);
			}
		}

		internal static void TryDeleteTemporaryFile(string path)
		{
			try
			{
				File.Delete(path);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				// An abandoned metadata file is harmless; cleanup must not mask the original failure.
			}
		}

		private static int Encode(byte[] data, Guid identity, NamespaceId ns, FilesystemUsageSnapshot snapshot, long timestamp)
		{
			using MemoryStream payload = new MemoryStream(data, 0, MaximumSize, writable: true);
			payload.SetLength(0);
			using BinaryWriter writer = new BinaryWriter(payload, Encoding.UTF8, leaveOpen: true);
			writer.Write(FormatVersion);
			writer.Write(identity.ToByteArray());
			byte[] name = Encoding.UTF8.GetBytes(ns.ToString());
			if (name.Length is 0 or > 1024)
			{
				throw new InvalidDataException("Invalid checkpoint namespace length.");
			}
			writer.Write((ushort)name.Length);
			writer.Write(name);
			writer.Write(timestamp);
			writer.Write(snapshot.NextLeaf);
			writer.Write(snapshot.LastReconciliationTicks);
			bool noneMeasured = true;
			bool allMeasured = true;
			foreach (long word in snapshot.MeasuredLeaves)
			{
				noneMeasured &= word == 0;
				allMeasured &= word == -1;
			}
			writer.Write((byte)(noneMeasured ? 0 : allMeasured ? 1 : 2));
			if (!noneMeasured && !allMeasured)
			{
				foreach (long word in snapshot.MeasuredLeaves)
				{
					writer.Write(word);
				}
			}
			ushort pageCount = 0;
			foreach (FilesystemLeafUsage[]? page in snapshot.Pages)
			{
				if (page != null && (CountEntries(page, churn: false) != 0 || CountEntries(page, churn: true) != 0))
				{
					pageCount++;
				}
			}
			writer.Write(pageCount);
			for (int pageIndex = 0; pageIndex < snapshot.Pages.Length; pageIndex++)
			{
				FilesystemLeafUsage[]? page = snapshot.Pages[pageIndex];
				if (page == null || (CountEntries(page, churn: false) == 0 && CountEntries(page, churn: true) == 0))
				{
					continue;
				}
				writer.Write((byte)pageIndex);
				WriteEntries(writer, page, churn: false);
				WriteEntries(writer, page, churn: true);
			}
			writer.Flush();
			writer.Write(Crc32Algorithm.Compute(data, 0, (int)payload.Length));
			writer.Flush();
			return (int)payload.Length;
		}

		private static ushort CountEntries(FilesystemLeafUsage[] page, bool churn)
		{
			ushort count = 0;
			foreach (FilesystemLeafUsage leaf in page.AsSpan(0, FilesystemUsageSnapshot.PageSize))
			{
				if ((churn ? leaf.ScanChurn : leaf.Bytes) != 0)
				{
					count++;
				}
			}
			return count;
		}

		private static void WriteEntries(BinaryWriter writer, FilesystemLeafUsage[] page, bool churn)
		{
			writer.Write(CountEntries(page, churn));
			for (int offset = 0; offset < FilesystemUsageSnapshot.PageSize; offset++)
			{
				long value = churn ? page[offset].ScanChurn : page[offset].Bytes;
				if (value != 0)
				{
					writer.Write((byte)offset);
					writer.Write7BitEncodedInt64(churn ? value : unchecked((value << 1) ^ (value >> 63)));
				}
			}
		}
	}
}
