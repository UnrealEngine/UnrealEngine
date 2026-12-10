// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.IO.Compression;
using System.IO.Hashing;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.ParallelZip;

namespace EpicGames.Benchmarks;

/// <summary>
/// Shapes of input that a zip implementation has to cope with. Real archives sit somewhere between these, but each one
/// breaks a different strategy: per-entry parallelism collapses on <see cref="FewLarge"/>, while per-entry overhead
/// dominates <see cref="ManySmall"/>.
/// </summary>
public enum ZipCorpusShape
{
	/// <summary>Tens of thousands of files of a few KB each.</summary>
	ManySmall,

	/// <summary>A handful of files of hundreds of MB each, as produced by a build's debug symbols.</summary>
	FewLarge,

	/// <summary>A long tail of small files alongside a few very large ones.</summary>
	Mixed,

	/// <summary>A single entry past four gigabytes, which is the point at which the archive needs zip64 records.</summary>
	Zip64,
}

/// <summary>
/// A directory of files used as benchmark input, either generated or an existing directory on disk.
/// </summary>
public sealed class ZipCorpus
{
	private ZipCorpus(DirectoryReference rootDir, IReadOnlyList<FileReference> files)
	{
		RootDir = rootDir;
		Files = files;

		foreach (FileReference file in files)
		{
			long length = file.ToFileInfo().Length;
			TotalSize += length;
			LargestFileSize = Math.Max(LargestFileSize, length);
		}
	}

	/// <summary>
	/// Root directory that entry names are relative to.
	/// </summary>
	public DirectoryReference RootDir { get; }

	/// <summary>
	/// Files making up the corpus, in a stable order.
	/// </summary>
	public IReadOnlyList<FileReference> Files { get; }

	/// <summary>
	/// Total size of the input files.
	/// </summary>
	public long TotalSize { get; }

	/// <summary>
	/// Size of the largest single file. A corpus whose largest file is a significant fraction of the total cannot be
	/// spread over many threads by per-entry parallelism alone.
	/// </summary>
	public long LargestFileSize { get; }

	/// <summary>
	/// Entries for the corpus, named relative to its root directory.
	/// </summary>
	public List<ParallelZipEntry> ToEntries(CompressionLevel level)
		=> [.. Files.Select(x => new ParallelZipEntry(x, x.MakeRelativeTo(RootDir).Replace(Path.DirectorySeparatorChar, '/'), 0, level))];

	/// <summary>
	/// Uses an existing directory as the corpus.
	/// </summary>
	public static ZipCorpus FromDirectory(DirectoryReference rootDir)
	{
		List<FileReference> files = [.. DirectoryReference.EnumerateFiles(rootDir, "*", SearchOption.AllDirectories)];
		files.Sort((lhs, rhs) => String.CompareOrdinal(lhs.FullName, rhs.FullName));
		return new ZipCorpus(rootDir, files);
	}

	/// <summary>
	/// Generates a corpus of the given shape, reusing it if a previous run already produced it.
	/// </summary>
	/// <param name="rootDir">Directory to generate the corpus in</param>
	/// <param name="shape">Distribution of file sizes to produce</param>
	/// <param name="totalSize">Approximate total size to generate</param>
	[SuppressMessage("Security", "CA5394:Do not use insecure randomness", Justification = "Generating deterministic benchmark data")]
	public static ZipCorpus Generate(DirectoryReference rootDir, ZipCorpusShape shape, long totalSize)
	{
		// A marker file records what the directory holds, so repeated benchmark runs do not regenerate gigabytes of input.
		FileReference marker = FileReference.Combine(rootDir, "Corpus.id");
		string expected = $"{shape}:{totalSize}:4";

		if (!FileReference.Exists(marker) || FileReference.ReadAllText(marker) != expected)
		{
			if (DirectoryReference.Exists(rootDir))
			{
				// Only a directory this method produced is ever emptied, and the marker is what proves that. The path
				// comes from the -corpusdir argument, so without this a mistyped or left over value would silently
				// delete whatever it happened to name.
				if (!FileReference.Exists(marker) && DirectoryReference.EnumerateFiles(rootDir, "*", SearchOption.AllDirectories).Any())
				{
					throw new InvalidOperationException(
						$"{rootDir} already has files in it and no {marker.GetFileName()}, so it was not generated as a corpus. " +
						$"Refusing to delete its contents; point -corpusdir at a new or previously generated directory.");
				}

				FileUtils.ForceDeleteDirectoryContents(rootDir);
			}
			DirectoryReference.CreateDirectory(rootDir);

			// Claim the directory before writing anything into it, so that a run killed partway leaves a marker saying
			// the contents are unfinished rather than no marker at all. Without this the guard above cannot tell an
			// abandoned corpus from a directory of someone else's work, and refuses to touch either: the fixed default
			// path under the temp directory would stay unusable until it was deleted by hand.
			FileReference.WriteAllText(marker, IncompleteMarker);

			foreach ((string name, long size, bool compressible) in PlanFiles(shape, totalSize))
			{
				FileReference file = FileReference.Combine(rootDir, name);
				DirectoryReference.CreateDirectory(file.Directory);
				WriteFile(file, size, StableSeed(name), compressible);
			}

			FileReference.WriteAllText(marker, expected);
		}

		List<FileReference> files = [.. DirectoryReference.EnumerateFiles(rootDir, "*", SearchOption.AllDirectories)
			.Where(x => x != marker)];
		files.Sort((lhs, rhs) => String.CompareOrdinal(lhs.FullName, rhs.FullName));

		return new ZipCorpus(rootDir, files);
	}

	private static IEnumerable<(string Name, long Size, bool Compressible)> PlanFiles(ZipCorpusShape shape, long totalSize)
	{
		switch (shape)
		{
			case ZipCorpusShape.ManySmall:
				{
					const long AverageSize = 24 * 1024;
					long count = Math.Max(totalSize / AverageSize, 1);
					for (long idx = 0; idx < count; idx++)
					{
						yield return ($"Small/{idx / 500:000}/File{idx:000000}.bin", AverageSize / 2 + (idx * 7919) % AverageSize, true);
					}
					break;
				}
			case ZipCorpusShape.FewLarge:
				{
					const long FileSize = 256 * 1024 * 1024;
					long count = Math.Max(totalSize / FileSize, 1);
					for (long idx = 0; idx < count; idx++)
					{
						yield return ($"Large/Symbols{idx:00}.pdb", FileSize, true);
					}
					break;
				}
			case ZipCorpusShape.Mixed:
				{
					// Roughly what a staged editor build looks like: most of the bytes in a few debug databases, most of
					// the file count in content and binaries.
					long largeBudget = (totalSize * 7) / 10;
					long largeSize = Math.Max(largeBudget / 6, 1);
					for (int idx = 0; idx < 6; idx++)
					{
						yield return ($"Mixed/Symbols{idx:00}.pdb", largeSize, true);
					}

					long smallBudget = totalSize - largeBudget;
					const long AverageSize = 48 * 1024;
					long count = Math.Max(smallBudget / AverageSize, 1);
					for (long idx = 0; idx < count; idx++)
					{
						yield return ($"Mixed/Content/{idx / 500:000}/File{idx:000000}.uasset", AverageSize / 2 + (idx * 6151) % AverageSize, true);
					}
					break;
				}
			case ZipCorpusShape.Zip64:
				{
					// Three fields overflow separately and each needs reaching. A first entry past four gigabytes puts zip64
					// records in its local header and the uncompressed size in its central directory record; a second entry
					// after it pushes a local header offset past the mark, which is the field the central directory carries
					// only for entries that follow one.
					//
					// That second part is why this entry is incompressible. The offset of whatever follows is governed by the
					// *compressed* size, so a first entry of compressible data would sit at perhaps a third of its size on
					// disk and leave the trailer's offset comfortably inside 32 bits, exercising nothing. Deflate cannot
					// shrink random bytes at any level, so the offset clears four gigabytes whatever level is being measured.
					yield return ("Zip64/Huge.bin", Math.Max(totalSize, 4L * 1024 * 1024 * 1024 + 1024 * 1024), false);
					yield return ("Zip64/Trailer.bin", 4096, true);
					break;
				}
			default:
				throw new ArgumentOutOfRangeException(nameof(shape));
		}
	}

	/// <summary>
	/// Marker contents while a corpus is being written. Any value other than the one for the requested shape and size
	/// means the directory is ours and its contents are to be replaced, so this needs only to differ from all of them.
	/// </summary>
	private const string IncompleteMarker = "incomplete";

	/// <summary>
	/// A seed derived from the entry name alone, so that regenerating a corpus reproduces the same bytes.
	/// </summary>
	/// <remarks>
	/// <see cref="String.GetHashCode()"/> and its <see cref="StringComparison"/> overloads cannot be used for this. .NET
	/// randomizes string hash codes per process, so seeding from one gives every regeneration different file contents,
	/// and measurements taken either side of a corpus rebuild stop being comparable.
	/// </remarks>
	private static int StableSeed(string name) => unchecked((int)Crc32.HashToUInt32(Encoding.UTF8.GetBytes(name)));

	/// <summary>
	/// Writes a file of the given size, either compressible or not.
	/// </summary>
	/// <remarks>
	/// Compressible content is built by repeatedly emitting fragments drawn from a small fixed pool, and the repetition is
	/// the point. Deflate at <see cref="CompressionLevel.Fastest"/> only emits fixed Huffman codes, so it cannot exploit a
	/// skewed byte distribution at all and falls back to stored blocks; data generated by picking bytes from a restricted
	/// alphabet therefore looks incompressible to it, which no real build output does. Recurring fragments give the LZ77
	/// stage matches to find, which is what actually makes binaries and debug databases compress. The pool spans well under
	/// deflate's 32KB window so fragments recur inside it.
	///
	/// Incompressible content is drawn straight from the generator instead, which no deflate level can shrink. That is
	/// wanted only where a compressed size has to stay close to its uncompressed one.
	/// </remarks>
	[SuppressMessage("Security", "CA5394:Do not use insecure randomness", Justification = "Generating deterministic benchmark data")]
	private static void WriteFile(FileReference file, long size, int seed, bool compressible)
	{
		const int BlockSize = 1024 * 1024;
		const int PoolCount = 512;

		Random random = new(seed);

		byte[][] pool = new byte[PoolCount][];
		for (int idx = 0; idx < PoolCount; idx++)
		{
			pool[idx] = new byte[random.Next(16, 48)];
			random.NextBytes(pool[idx]);
		}

		// Rented for the same reason as the hashing buffer: a megabyte lands on the large object heap, and one per file
		// across tens of thousands of files is a great deal of garbage that only a gen2 collection reclaims. Every use
		// below is bounded by BlockSize rather than the array's own length, because a rented array may be longer than
		// asked for and drawing random bytes across the whole of it would consume a different amount of the sequence,
		// changing the contents of this file and every file generated after it.
		byte[] block = ArrayPool<byte>.Shared.Rent(BlockSize);
		try
		{
			using FileStream stream = FileReference.Open(file, FileMode.Create, FileAccess.Write);
			for (long written = 0; written < size;)
			{
				int filled = 0;
				if (!compressible)
				{
					random.NextBytes(block.AsSpan(0, BlockSize));
					filled = BlockSize;
				}

				while (filled < BlockSize)
				{
					byte[] fragment = pool[random.Next(PoolCount)];
					int count = Math.Min(fragment.Length, BlockSize - filled);
					fragment.AsSpan(0, count).CopyTo(block.AsSpan(filled));
					filled += count;
				}

				int write = (int)Math.Min(BlockSize, size - written);
				stream.Write(block, 0, write);
				written += write;
			}
		}
		finally
		{
			ArrayPool<byte>.Shared.Return(block);
		}
	}
}

/// <summary>
/// Zip implementations under comparison.
/// </summary>
public enum ZipImplementation
{
	/// <summary>What CommandUtils.ZipFiles did before: one ZipArchive, one entry at a time, on one thread.</summary>
	FrameworkZipArchive,

	/// <summary>Block parallel writer.</summary>
	ParallelZipWriter,
}

/// <summary>
/// Runs a zip implementation over a corpus.
/// </summary>
public static class ZipRunner
{
	/// <summary>
	/// Creates an archive of the corpus and returns the resulting statistics.
	/// </summary>
	public static async Task<ParallelZipStats> RunAsync(ZipCorpus corpus, FileReference outputFile, ZipImplementation implementation, ParallelZipOptions options, CompressionLevel level)
	{
		if (implementation == ZipImplementation.ParallelZipWriter)
		{
			return await ParallelZipWriter.CreateAsync(outputFile, corpus.ToEntries(level), options);
		}

		return RunFrameworkZipArchive(corpus, outputFile, level);
	}

	private static ParallelZipStats RunFrameworkZipArchive(ZipCorpus corpus, FileReference outputFile, CompressionLevel level)
	{
		DirectoryReference.CreateDirectory(outputFile.Directory);
		if (FileReference.Exists(outputFile))
		{
			FileUtils.ForceDeleteFile(outputFile);
		}

		System.Diagnostics.Stopwatch timer = System.Diagnostics.Stopwatch.StartNew();

		using (ZipArchive archive = ZipFile.Open(outputFile.FullName, ZipArchiveMode.Create))
		{
			foreach (FileReference file in corpus.Files)
			{
				string name = file.MakeRelativeTo(corpus.RootDir).Replace(Path.DirectorySeparatorChar, '/');
				archive.CreateEntryFromFile_CrossPlatform(file.FullName, name, level);
			}
		}

		timer.Stop();

		return new ParallelZipStats(
			corpus.Files.Count,
			corpus.TotalSize,
			outputFile.ToFileInfo().Length,
			WorkerCount: 1,
			timer.Elapsed,
			WriterStallTime: TimeSpan.Zero,
			ReaderStallTime: TimeSpan.Zero);
	}
}
