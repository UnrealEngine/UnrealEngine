// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using SkiaSharp;

namespace EpicGames.Images.Tests;

/// <summary>
/// Writes source images for the tests and reads back what the code under test wrote.
/// </summary>
internal static class TestImages
{
	/// <summary>
	/// Writes an opaque PNG where every pixel's colour comes from its position, so moved or resampled pixels show up.
	/// </summary>
	public static void WritePattern(string path, int width, int height)
	{
		using SKBitmap bitmap = new(new SKImageInfo(width, height, SKColorType.Rgba8888, SKAlphaType.Opaque));
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
			{
				bitmap.SetPixel(x, y, new SKColor((byte)(x * 255 / Math.Max(1, width - 1)), (byte)(y * 255 / Math.Max(1, height - 1)), (byte)((x + y) % 2 * 255)));
			}
		}
		Write(path, bitmap);
	}

	/// <summary>
	/// Writes a PNG with the given colours, which may be translucent, in row order.
	/// </summary>
	public static void WritePixels(string path, int width, int height, params SKColor[] colors)
	{
		using SKBitmap bitmap = new(new SKImageInfo(width, height, SKColorType.Rgba8888, SKAlphaType.Unpremul));
		for (int i = 0; i < colors.Length; i++)
		{
			bitmap.SetPixel(i % width, i / width, colors[i]);
		}
		Write(path, bitmap);
	}

	public static SKBitmap Read(string path)
	{
		return SKBitmap.Decode(path) ?? throw new InvalidDataException($"Unable to decode {path}");
	}

	public static SKEncodedImageFormat GetFormat(string path)
	{
		using SKCodec codec = SKCodec.Create(path);
		return codec.EncodedFormat;
	}

	/// <summary>
	/// Reads the luma sampling factors from a JPEG's frame header: 0x11 when chroma is at full resolution (4:4:4) and 0x22
	/// when it's halved in both directions (4:2:0).
	/// </summary>
	public static byte GetJpegLumaSampling(string path)
	{
		byte[] data = File.ReadAllBytes(path);
		for (int offset = 2; offset + 4 <= data.Length;)
		{
			byte marker = data[offset + 1];
			int length = (data[offset + 2] << 8) | data[offset + 3];
			if (marker is >= 0xC0 and <= 0xC2)
			{
				// The segment length, precision, height, width and component count come before the first component's ID
				// and sampling factors.
				return data[offset + 11];
			}
			offset += 2 + length;
		}
		throw new InvalidDataException($"{path} has no JPEG frame header");
	}

	private static void Write(string path, SKBitmap bitmap)
	{
		using FileStream stream = File.Create(path);
		if (!bitmap.Encode(stream, SKEncodedImageFormat.Png, 100))
		{
			throw new IOException($"Unable to write {path}");
		}
	}
}
