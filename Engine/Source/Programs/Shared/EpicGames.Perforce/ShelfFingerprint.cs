// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Globalization;
using System.Text;
using EpicGames.Core;

namespace EpicGames.Perforce;

/// <summary>
/// A single shelved file contributing to a shelf fingerprint
/// </summary>
/// <param name="DepotPath">Path to the file in depot syntax</param>
/// <param name="Action">Action performed on the file. Deletes contribute their path with no digest.</param>
/// <param name="Digest">Hex encoded MD5 digest of the shelved content, or null for deletes</param>
public readonly record struct ShelfFingerprintFile(string DepotPath, FileAction Action, string? Digest);

/// <summary>
/// Computes an order independent content fingerprint for the files in a shelved changelist.
///
/// The fingerprint is the wrapping 64 bit sum, over every file, of the first eight bytes (little
/// endian) of MD5(UTF8(asciiLowerFold(depotPath + digestHex))). A delete has no digest, so it folds
/// its depot path alone; that is what keeps a shelf which removes a file distinguishable from one
/// that never contained it. Because addition commutes the result does not depend on the order in
/// which files are supplied, so callers may pass records straight from a 'p4 describe -s -S'
/// response without sorting them first.
///
/// This must stay byte compatible with FSubmitToolCoreUtils::TryHashShelfDigests on the editor side,
/// so the case fold is ASCII only and hand rolled: ToLowerInvariant and FString::ToLower disagree
/// with each other outside the ASCII range.
/// </summary>
public static class ShelfFingerprint
{
	/// <summary>
	/// Identifier for the current fingerprint algorithm, for use in serialized payloads. Bump this if
	/// the hash construction ever changes, so consumers can tell that an old value is not comparable.
	/// </summary>
	public const string AlgorithmVersion = "v1";

	/// <summary>
	/// Separator between the fields of a payload produced by <see cref="FormatPayload"/>
	/// </summary>
	const char PayloadSeparator = ':';

	/// <summary>
	/// Number of bytes from each file's MD5 digest that contribute to the fingerprint
	/// </summary>
	const int NumHashBytesUsed = sizeof(ulong);

	/// <summary>
	/// Tests whether a file action removes content from the depot, and so has no shelved digest to hash.
	/// Both delete forms are treated the same way, matching the editor side which maps 'delete' and
	/// 'move/delete' onto a single deleted state.
	/// </summary>
	/// <param name="action">Action to test</param>
	/// <returns>True if the action deletes the file</returns>
	public static bool IsDeleteAction(FileAction action)
	{
		return action == FileAction.Delete || action == FileAction.MoveDelete;
	}

	/// <summary>
	/// Computes the fingerprint for a set of shelved files
	/// </summary>
	/// <param name="files">Files to hash. Order is irrelevant. A missing digest is only permitted on a file whose action is a delete.</param>
	/// <param name="fingerprint">On success, receives the fingerprint. Zero on failure.</param>
	/// <param name="fileCount">On success, receives the number of files that contributed to the fingerprint. Zero on failure.</param>
	/// <returns>True if a complete fingerprint was computed. False if any non-deleted file was missing a
	/// digest, in which case no fingerprint is produced at all; a hash of the remaining subset would be
	/// indistinguishable from a valid fingerprint and would report a changed shelf as unchanged.</returns>
	public static bool TryCompute(IEnumerable<ShelfFingerprintFile> files, out ulong fingerprint, out int fileCount)
	{
		ulong result = 0;
		int count = 0;

		foreach (ShelfFingerprintFile file in files)
		{
			// p4 reports no digest for a delete, so its path alone carries the change.
			string digest = file.Digest ?? String.Empty;
			if (digest.Length == 0 && !IsDeleteAction(file.Action))
			{
				fingerprint = 0;
				fileCount = 0;
				return false;
			}

			// unchecked because the wrap is the algorithm, not an accident. Without it a project setting
			// CheckForOverflowUnderflow would throw partway through a large shelf.
			unchecked
			{
				result += HashFile(file.DepotPath, digest);
			}
			count++;
		}

		fingerprint = result;
		fileCount = count;
		return true;
	}

	/// <summary>
	/// Computes the fingerprint for the shelved files in a 'p4 describe -S' response
	/// </summary>
	/// <param name="files">Shelved file records to hash</param>
	/// <param name="fingerprint">On success, receives the fingerprint. Zero on failure.</param>
	/// <param name="fileCount">On success, receives the number of files that contributed to the fingerprint. Zero on failure.</param>
	/// <returns>True if a complete fingerprint was computed</returns>
	public static bool TryCompute(IEnumerable<DescribeFileRecord> files, out ulong fingerprint, out int fileCount)
	{
		return TryCompute(EnumerateFiles(files), out fingerprint, out fileCount);
	}

	/// <summary>
	/// Projects describe records onto the records used by the hash
	/// </summary>
	/// <param name="files">Records to project</param>
	/// <returns>Sequence of files to hash</returns>
	static IEnumerable<ShelfFingerprintFile> EnumerateFiles(IEnumerable<DescribeFileRecord> files)
	{
		foreach (DescribeFileRecord file in files)
		{
			yield return new ShelfFingerprintFile(file.DepotFile, file.Action, file.Digest);
		}
	}

	/// <summary>
	/// Computes a single file's contribution to the fingerprint
	/// </summary>
	/// <param name="depotPath">Path to the file in depot syntax</param>
	/// <param name="digest">Hex encoded MD5 digest of the file's shelved content, empty for a delete</param>
	/// <returns>First eight bytes of the MD5 of the folded path and digest, read as a little endian integer</returns>
	public static ulong HashFile(string depotPath, string digest)
	{
		// Fold the concatenation rather than the parts; the editor side appends the digest to the path
		// and folds the whole string. Depot path and digest case both vary between p4 commands.
		StringBuilder builder = new(depotPath.Length + digest.Length);
		AppendAsciiLowerFold(builder, depotPath);
		AppendAsciiLowerFold(builder, digest);

		// UTF-8 without a BOM, to match the bytes the editor side hashes.
		byte[] bytes = Encoding.UTF8.GetBytes(builder.ToString());
		Md5Hash hash = Md5Hash.Compute(bytes);
		return BinaryPrimitives.ReadUInt64LittleEndian(hash.Span.Slice(0, NumHashBytesUsed));
	}

	/// <summary>
	/// Appends a string to a buffer, mapping 'A' to 'Z' to lower case and leaving every other character,
	/// including all non-ASCII characters, untouched
	/// </summary>
	/// <param name="builder">Buffer to append to</param>
	/// <param name="text">Text to append</param>
	static void AppendAsciiLowerFold(StringBuilder builder, string text)
	{
		for (int idx = 0; idx < text.Length; idx++)
		{
			char character = text[idx];
			builder.Append((character >= 'A' && character <= 'Z') ? (char)(character + ('a' - 'A')) : character);
		}
	}

	/// <summary>
	/// Formats a fingerprint in the canonical zero padded, upper case, hex form used in reports
	/// </summary>
	/// <param name="fingerprint">Fingerprint to format</param>
	/// <returns>Formatted fingerprint</returns>
	public static string Format(ulong fingerprint)
	{
		return fingerprint.ToString("X16", CultureInfo.InvariantCulture);
	}

	/// <summary>
	/// Formats a fingerprint and its file count into a self describing payload, e.g. "v1:D392F92225C1E4D8:7".
	/// The leading <see cref="AlgorithmVersion"/> lets a consumer reject a payload produced by a hash
	/// construction it does not understand, rather than silently comparing incomparable values. The file
	/// count lets a consumer report how many files have changed, not just that something has.
	/// </summary>
	/// <param name="fingerprint">Fingerprint to format</param>
	/// <param name="fileCount">Number of files that contributed to the fingerprint</param>
	/// <returns>The formatted payload</returns>
	public static string FormatPayload(ulong fingerprint, int fileCount)
	{
		return $"{AlgorithmVersion}{PayloadSeparator}{Format(fingerprint)}{PayloadSeparator}{fileCount.ToString(CultureInfo.InvariantCulture)}";
	}

	/// <summary>
	/// Parses a payload produced by <see cref="FormatPayload"/>
	/// </summary>
	/// <param name="payload">Payload to parse</param>
	/// <param name="algorithmVersion">On success, the algorithm version the payload was produced with</param>
	/// <param name="fingerprint">On success, the fingerprint</param>
	/// <param name="fileCount">On success, the number of files that contributed to the fingerprint</param>
	/// <returns>True if the payload was well formed: exactly three colon separated fields, a 16 hex digit
	/// fingerprint, and an integer file count. Does not check that <paramref name="algorithmVersion"/>
	/// matches <see cref="AlgorithmVersion"/>; callers that only understand the current algorithm must check
	/// that themselves so they can tell "malformed" apart from "a newer/older version I can't compare".</returns>
	public static bool TryParsePayload(string payload, out string algorithmVersion, out ulong fingerprint, out int fileCount)
	{
		algorithmVersion = String.Empty;
		fingerprint = 0;
		fileCount = 0;

		string[] parts = payload.Split(PayloadSeparator);
		if (parts.Length != 3)
		{
			return false;
		}

		// Exactly 16 hex digits, matching what Format always produces; a shorter or longer value never
		// came from this algorithm, so it must fail rather than parse to some other magnitude.
		if (parts[1].Length != 16 || !UInt64.TryParse(parts[1], NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out ulong parsedFingerprint))
		{
			return false;
		}

		// Allows a leading sign, since the editor side's IsNumeric() check on this field does too.
		if (!Int32.TryParse(parts[2], NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out int parsedFileCount))
		{
			return false;
		}

		algorithmVersion = parts[0];
		fingerprint = parsedFingerprint;
		fileCount = parsedFileCount;
		return true;
	}
}
