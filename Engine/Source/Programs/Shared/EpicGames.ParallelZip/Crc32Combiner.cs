// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.ParallelZip;

/// <summary>
/// Combines the CRC-32 values of adjacent blocks, so that blocks hashed independently on separate threads can yield the
/// CRC of the whole. This is the GF(2) matrix method from zlib's crc32_combine.
/// </summary>
internal static class Crc32Combiner
{
	/// <summary>
	/// Returns the CRC of the concatenation of two blocks.
	/// </summary>
	/// <param name="crc1">CRC of the first block</param>
	/// <param name="crc2">CRC of the second block</param>
	/// <param name="length2">Length of the second block in bytes</param>
	public static uint Combine(uint crc1, uint crc2, long length2)
	{
		if (length2 <= 0)
		{
			return crc1;
		}

		Span<uint> even = stackalloc uint[32];
		Span<uint> odd = stackalloc uint[32];

		// Operator for a single zero bit, i.e. the reflected CRC-32 polynomial.
		odd[0] = 0xedb88320;
		uint row = 1;
		for (int idx = 1; idx < 32; idx++)
		{
			odd[idx] = row;
			row <<= 1;
		}

		MatrixSquare(even, odd);
		MatrixSquare(odd, even);

		do
		{
			MatrixSquare(even, odd);
			if ((length2 & 1) != 0)
			{
				crc1 = MatrixTimes(even, crc1);
			}
			length2 >>= 1;
			if (length2 == 0)
			{
				break;
			}

			MatrixSquare(odd, even);
			if ((length2 & 1) != 0)
			{
				crc1 = MatrixTimes(odd, crc1);
			}
			length2 >>= 1;
		}
		while (length2 != 0);

		return crc1 ^ crc2;
	}

	private static uint MatrixTimes(ReadOnlySpan<uint> matrix, uint vector)
	{
		uint sum = 0;
		for (int idx = 0; vector != 0; idx++, vector >>= 1)
		{
			if ((vector & 1) != 0)
			{
				sum ^= matrix[idx];
			}
		}
		return sum;
	}

	private static void MatrixSquare(Span<uint> square, ReadOnlySpan<uint> matrix)
	{
		for (int idx = 0; idx < 32; idx++)
		{
			square[idx] = MatrixTimes(matrix, matrix[idx]);
		}
	}
}
