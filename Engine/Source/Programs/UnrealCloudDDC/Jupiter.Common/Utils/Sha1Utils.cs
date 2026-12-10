// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Security.Cryptography;
using System.Threading.Tasks;

namespace Jupiter
{
	public static class Sha1Utils
	{
		public static async Task<string> GetSHA1AsStringAsync(byte[] payload)
		{
			return await Task.Run(() => GetSHA1AsString(payload));
		}

		public static byte[] GetSHA1(byte[] payload)
		{
			using SHA1 sha1 = SHA1.Create();
			return sha1.ComputeHash(payload);
		}

		public static byte[] GetSHA1(byte[] payload, int offset, int count)
		{
			using SHA1 sha1 = SHA1.Create();
			return sha1.ComputeHash(payload, offset, count);
		}

		public static string GetSHA1AsString(byte[] payload)
		{
			byte[] sha1 = GetSHA1(payload);

			return StringUtils.FormatAsHexString(sha1);
		}
	}

	public class ByteArrayComparer : EqualityComparer<byte[]>, IComparer<byte[]>
	{
		/// <summary>
		/// Compares byte arrays by their contents. Hides <see cref="EqualityComparer{T}.Default"/>, which for
		/// <c>byte[]</c> compares by reference - without this the inherited name compiles and silently does that.
		/// </summary>
		public static new ByteArrayComparer Default { get; } = new ByteArrayComparer();

		public override bool Equals(byte[]? a, byte[]? b)
		{
			if (a == null)
			{
				return b == null;
			}

			if (b == null)
			{
				return false;
			}

			// SequenceEqual already reports differing lengths as unequal, and it compares a vector at a time rather
			// than a byte at a time. This runs once per replayed log entry during a hydration and once per write in
			// the identical-bytes suppression check, so the byte-at-a-time loop it replaces was not cheap.
			return a.AsSpan().SequenceEqual(b);
		}

		/// <summary>
		/// FNV-1a over eight bytes at a time, tail byte-wise.
		///
		/// Replaces a rotate-xor that consumed one byte per iteration with a serial dependency between iterations, so a
		/// 20-byte key cost twenty dependent operations to hash - paid on every dictionary probe, of which a single
		/// large partition hydration performs about fifteen million.
		///
		/// Deliberately length generic rather than assuming the 20 bytes a content hash holds: <see cref="Jupiter.Implementation.ContentHash"/>
		/// does not enforce its length, and callers do hash short arrays, so reading fixed-size words without checking
		/// what is left would read out of bounds.
		/// </summary>
		public override int GetHashCode(byte[] a)
		{
			// The previous implementation dereferenced the array immediately, so a null argument kept throwing rather
			// than silently hashing as if it were empty - which would collide with a genuinely empty array.
			ArgumentNullException.ThrowIfNull(a);

			const ulong Prime = 0x100000001b3UL;
			ulong hash = 0xcbf29ce484222325UL;

			ReadOnlySpan<byte> bytes = a;
			int i = 0;
			while (i + sizeof(ulong) <= bytes.Length)
			{
				hash = (hash ^ BinaryPrimitives.ReadUInt64LittleEndian(bytes[i..])) * Prime;
				i += sizeof(ulong);
			}

			while (i < bytes.Length)
			{
				hash = (hash ^ bytes[i]) * Prime;
				i++;
			}

			return unchecked((int)(hash ^ (hash >> 32)));
		}

		public int Compare(byte[]? x, byte[]? y)
		{
			if (x == null)
			{
				return -1;
			}

			if (y == null)
			{
				return 1;
			}

			for (int i = 0; i < x.Length; i++)
			{
				byte a = x[i];
				byte b = y[i];

				int comp = a.CompareTo(b);
				if (comp != 0)
				{
					return comp;
				}
			}

			return 0;
		}
	}
}
