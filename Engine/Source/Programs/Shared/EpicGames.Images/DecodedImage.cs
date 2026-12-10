// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Runtime.InteropServices;
using SkiaSharp;

namespace EpicGames.Images;

/// <summary>
/// An image decoded to 8-bit RGBA with straight alpha and no colour management, encoded with default qualities and JPEG
/// chroma subsampling that match a previous implementation's behaviour.
/// </summary>
internal sealed class DecodedImage : IDisposable
{
	private DecodedImage(SKBitmap bitmap, SKEncodedImageFormat sourceFormat)
	{
		_bitmap = bitmap;
		SourceFormat = sourceFormat;
	}

	/// <summary>
	/// The default JPEG quality, to match a previous implementation's behaviour.
	/// </summary>
	public const int DefaultJpegQuality = 92;

	/// <summary>
	/// The default PNG and WebP quality, to match a previous implementation's behaviour.
	/// </summary>
	public const int DefaultQuality = 75;

	public int Width => _bitmap.Width;

	public int Height => _bitmap.Height;

	public SKEncodedImageFormat SourceFormat { get; }

	/// <summary>
	/// The pixels, owned by this instance and replaced by operations that change the size.
	/// </summary>
	public SKBitmap Bitmap => _bitmap;

	/// <summary>
	/// Decodes any format SkiaSharp reads. The whole file is read first, so saving back to the same path is safe.
	/// </summary>
	public static DecodedImage Load(string path)
	{
		SkiaSharpNativeLibrary.EnsureResolver();
		byte[] data = File.ReadAllBytes(path);
		using MemoryStream stream = new(data, false);
		using SKCodec codec = SKCodec.Create(stream, out SKCodecResult createResult);
		if (createResult != SKCodecResult.Success)
		{
			throw new InvalidDataException($"Unable to decode image {path}: {createResult}");
		}

		// Unpremultiplied so translucent pixels keep their colour, and no colour space so nothing is colour converted.
		SKAlphaType alphaType = codec.Info.AlphaType == SKAlphaType.Opaque ? SKAlphaType.Opaque : SKAlphaType.Unpremul;
		SKImageInfo info = new(codec.Info.Width, codec.Info.Height, SKColorType.Rgba8888, alphaType);
		SKBitmap bitmap = AllocateBitmap(info);
		// IncompleteInput fails too: the rows past the end of a truncated file come back blank, and a caller that saves
		// over the source or deletes it afterwards would lose the rest of the image.
		SKCodecResult result = codec.GetPixels(info, bitmap.GetPixels());
		if (result != SKCodecResult.Success)
		{
			bitmap.Dispose();
			throw new InvalidDataException($"Unable to decode image {path}: {result}");
		}
		return new DecodedImage(bitmap, codec.EncodedFormat);
	}

	public static DecodedImage CreateSolidColor(int width, int height, SKColor color)
	{
		SkiaSharpNativeLibrary.EnsureResolver();
		SKBitmap bitmap = AllocateBitmap(new SKImageInfo(width, height, SKColorType.Rgba8888, SKAlphaType.Opaque));
		bitmap.Erase(color);
		return new DecodedImage(bitmap, SKEncodedImageFormat.Png);
	}

	/// <summary>
	/// The format a file extension selects: .jpg, .jpeg, .png or .webp.
	/// </summary>
	public static bool TryGetFormatFromExtension(string path, out SKEncodedImageFormat format)
	{
		string extension = Path.GetExtension(path);
		if (extension.Equals(".jpg", StringComparison.OrdinalIgnoreCase) || extension.Equals(".jpeg", StringComparison.OrdinalIgnoreCase))
		{
			format = SKEncodedImageFormat.Jpeg;
			return true;
		}
		if (extension.Equals(".png", StringComparison.OrdinalIgnoreCase))
		{
			format = SKEncodedImageFormat.Png;
			return true;
		}
		if (extension.Equals(".webp", StringComparison.OrdinalIgnoreCase))
		{
			format = SKEncodedImageFormat.Webp;
			return true;
		}
		format = default;
		return false;
	}

	public static SKEncodedImageFormat GetFormatFromExtension(string path)
	{
		if (!TryGetFormatFromExtension(path, out SKEncodedImageFormat format))
		{
			throw new NotSupportedException($"Can't write images with the extension of {path}; only .jpg, .jpeg, .png and .webp are supported");
		}
		return format;
	}

	/// <summary>
	/// The height that keeps the aspect ratio at a width, rounded to match a previous implementation's behaviour.
	/// </summary>
	public int HeightForWidth(int width) => Math.Max(1, (int)Math.Floor((double)width * Height / Width + 0.5));

	public void Dispose()
	{
		_bitmap.Dispose();
	}

	/// <summary>
	/// Resizes by a factor, truncating each dimension to match a previous implementation's behaviour, but keeping at
	/// least one pixel.
	/// </summary>
	public void Scale(float scale)
	{
		Resize(Math.Max(1, (int)(uint)(Width * scale)), Math.Max(1, (int)(uint)(Height * scale)));
	}

	/// <summary>
	/// Resizes with bilinear filtering between mipmap levels, which avoids aliasing at large reductions.
	/// </summary>
	public void Resize(int width, int height)
	{
		ArgumentOutOfRangeException.ThrowIfLessThan(width, 1);
		ArgumentOutOfRangeException.ThrowIfLessThan(height, 1);
		if (width == Width && height == Height)
		{
			return;
		}
		if (_bitmap.AlphaType == SKAlphaType.Opaque)
		{
			Replace(ResizeBitmap(_bitmap, width, height));
			return;
		}

		// Resized premultiplied so that colour is weighted by alpha, to match a previous implementation's behaviour.
		// Skia resizes straight alpha without weighting, which mixes in the colour of transparent pixels and darkens
		// the edges of translucent areas. Half floats, because premultiplying into 8 bits loses most of the colour of
		// nearly transparent pixels.
		using SKBitmap premultiplied = ConvertPixels(_bitmap, SKColorType.RgbaF16, SKAlphaType.Premul);
		using SKBitmap resized = ResizeBitmap(premultiplied, width, height);
		Replace(ConvertPixels(resized, SKColorType.Rgba8888, SKAlphaType.Unpremul));
	}

	/// <summary>
	/// Scales to fit within the given size keeping the aspect ratio, centred on an opaque black canvas of that size.
	/// </summary>
	public void FitToCanvas(int width, int height)
	{
		if (width == Width && height == Height)
		{
			return;
		}
		double scale = Math.Min((double)width / Width, (double)height / Height);
		float drawWidth = (float)(Width * scale);
		float drawHeight = (float)(Height * scale);
		SKBitmap canvasBitmap = AllocateBitmap(new SKImageInfo(width, height, SKColorType.Rgba8888, SKAlphaType.Opaque));
		using (SKCanvas canvas = new(canvasBitmap))
		using (SKImage image = SKImage.FromBitmap(_bitmap))
		{
			canvas.Clear(SKColors.Black);
			SKRect destination = SKRect.Create((width - drawWidth) / 2, (height - drawHeight) / 2, drawWidth, drawHeight);
			canvas.DrawImage(image, destination, new SKSamplingOptions(SKFilterMode.Linear, SKMipmapMode.Linear));
		}
		Replace(canvasBitmap);
	}

	/// <summary>
	/// Rotates clockwise by a multiple of 90 degrees, which moves pixels exactly.
	/// </summary>
	/// <exception cref="ArgumentException">The angle isn't a multiple of 90 degrees.</exception>
	public void Rotate(double degrees)
	{
		double normalized = ((degrees % 360) + 360) % 360;
		if (normalized % 90 != 0)
		{
			throw new ArgumentException($"Can't rotate by {degrees} degrees; only multiples of 90 are supported", nameof(degrees));
		}
		for (int turn = 0; turn < (int)(normalized / 90); turn++)
		{
			RotateQuarterTurn();
		}
	}

	public void FlipVertically()
	{
		Span<byte> pixels = _bitmap.GetPixelSpan();
		int rowBytes = _bitmap.RowBytes;
		byte[] temporary = new byte[rowBytes];
		for (int top = 0, bottom = Height - 1; top < bottom; top++, bottom--)
		{
			Span<byte> topRow = pixels.Slice(top * rowBytes, rowBytes);
			Span<byte> bottomRow = pixels.Slice(bottom * rowBytes, rowBytes);
			topRow.CopyTo(temporary);
			bottomRow.CopyTo(topRow);
			temporary.CopyTo(bottomRow);
		}
	}

	public void FlipHorizontally()
	{
		Span<byte> pixels = _bitmap.GetPixelSpan();
		for (int y = 0; y < Height; y++)
		{
			Span<uint> row = MemoryMarshal.Cast<byte, uint>(pixels.Slice(y * _bitmap.RowBytes, Width * 4));
			row.Reverse();
		}
	}

	/// <summary>
	/// Encodes at the given quality, else the format's default. To match a previous implementation's behaviour, JPEGs
	/// use 4:4:4 chroma subsampling at quality 90 and above and 4:2:0 below, and PNGs use the quality's tens digit as
	/// the zlib level, but at least 1, since level 0 doesn't compress at all. JPEGs drop alpha, and PNGs use adaptive
	/// filtering.
	/// </summary>
	public void Save(string path, SKEncodedImageFormat format, int? quality)
	{
		int resolvedQuality = quality ?? (format == SKEncodedImageFormat.Jpeg ? DefaultJpegQuality : DefaultQuality);
		using SKPixmap pixmap = _bitmap.PeekPixels();
		using MemoryStream stream = new();
		bool encoded = format switch
		{
			SKEncodedImageFormat.Jpeg => pixmap.Encode(stream, new SKJpegEncoderOptions(resolvedQuality, resolvedQuality >= 90 ? SKJpegEncoderDownsample.Downsample444 : SKJpegEncoderDownsample.Downsample420, SKJpegEncoderAlphaOption.Ignore)),
			SKEncodedImageFormat.Png => pixmap.Encode(stream, new SKPngEncoderOptions(SKPngEncoderFilterFlags.AllFilters, Math.Clamp(resolvedQuality / 10, 1, 9))),
			SKEncodedImageFormat.Webp => pixmap.Encode(stream, new SKWebpEncoderOptions(SKWebpEncoderCompression.Lossy, resolvedQuality)),
			_ => throw new NotSupportedException($"Can't write {format} images; only JPEG, PNG and WebP are supported"),
		};
		if (!encoded)
		{
			throw new IOException($"Unable to encode {path} as {format}");
		}

		// Written only once encoding has succeeded, so a failure never truncates the source when saving in place.
		using FileStream file = File.Create(path);
		stream.Position = 0;
		stream.CopyTo(file);
	}

	private SKBitmap _bitmap;

	/// <summary>
	/// Allocates the pixels up front, so a size too big to allocate throws something callers expect instead of the plain
	/// Exception SKBitmap's constructor throws.
	/// </summary>
	/// <exception cref="InvalidOperationException">The pixels couldn't be allocated.</exception>
	private static SKBitmap AllocateBitmap(SKImageInfo info)
	{
		SKBitmap bitmap = new();
		if (!bitmap.TryAllocPixels(info))
		{
			bitmap.Dispose();
			throw new InvalidOperationException($"Unable to allocate a {info.Width}x{info.Height} image");
		}
		return bitmap;
	}

	private static SKBitmap ConvertPixels(SKBitmap source, SKColorType colorType, SKAlphaType alphaType)
	{
		SKBitmap converted = AllocateBitmap(new SKImageInfo(source.Width, source.Height, colorType, alphaType));
		using SKPixmap pixmap = source.PeekPixels();
		if (!pixmap.ReadPixels(converted.Info, converted.GetPixels(), converted.RowBytes))
		{
			converted.Dispose();
			throw new InvalidOperationException($"Unable to convert a {source.Width}x{source.Height} image to {colorType} with {alphaType} alpha");
		}
		return converted;
	}

	private static SKBitmap ResizeBitmap(SKBitmap source, int width, int height)
	{
		SKImageInfo info = new(width, height, source.ColorType, source.AlphaType);
		return source.Resize(info, new SKSamplingOptions(SKFilterMode.Linear, SKMipmapMode.Linear)) ?? throw new InvalidOperationException($"Unable to resize a {source.Width}x{source.Height} image to {width}x{height}");
	}

	private void RotateQuarterTurn()
	{
		int width = Width;
		int height = Height;
		SKBitmap rotated = AllocateBitmap(new SKImageInfo(height, width, SKColorType.Rgba8888, _bitmap.AlphaType));
		ReadOnlySpan<byte> sourcePixels = _bitmap.GetPixelSpan();
		Span<byte> rotatedPixels = rotated.GetPixelSpan();
		int sourceRowBytes = _bitmap.RowBytes;
		int rotatedRowBytes = rotated.RowBytes;
		for (int y = 0; y < height; y++)
		{
			ReadOnlySpan<uint> sourceRow = MemoryMarshal.Cast<byte, uint>(sourcePixels.Slice(y * sourceRowBytes, width * 4));
			int column = height - 1 - y;
			for (int x = 0; x < width; x++)
			{
				MemoryMarshal.Write(rotatedPixels.Slice(x * rotatedRowBytes + column * 4, 4), sourceRow[x]);
			}
		}
		Replace(rotated);
	}

	private void Replace(SKBitmap bitmap)
	{
		_bitmap.Dispose();
		_bitmap = bitmap;
	}
}
