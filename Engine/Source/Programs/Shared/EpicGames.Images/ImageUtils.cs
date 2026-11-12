// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using SkiaSharp;

namespace EpicGames.Images;

/// <summary>
/// Rewrites image files at a different scale, format or quality. Pixels are handled with 8 bits per channel, so a 16-bit
/// PNG is written back with 8.
/// </summary>
public static class ImageUtils
{
	/// <summary>
	/// Resave an image file as a .jpg file, with the specified quality and scale.
	/// </summary>
	public static void ResaveImageAsJpgWithScaleAndQuality(string srcImagePath, string dstImagePath, float scale, int jpgQuality)
	{
		ResaveImageScaleAndQuality(srcImagePath, dstImagePath, SKEncodedImageFormat.Jpeg, scale, jpgQuality);
	}

	/// <summary>
	/// Resave an image file as a .png file, with the specified quality and scale.
	/// </summary>
	public static void ResaveImageAsPngWithScaleAndQuality(string srcImagePath, string dstImagePath, float scale, int pngQuality)
	{
		ResaveImageScaleAndQuality(srcImagePath, dstImagePath, SKEncodedImageFormat.Png, scale, pngQuality);
	}

	/// <summary>
	/// Rewrites an image in the format its destination extension selects (.jpg, .jpeg, .png or .webp): JPEG at quality 92
	/// with 4:4:4 chroma, or PNG or WebP at quality 75.
	/// </summary>
	/// <exception cref="NotSupportedException">The destination extension isn't one of the supported formats.</exception>
	public static void ConvertImage(string srcImagePath, string dstImagePath)
	{
		SKEncodedImageFormat format = DecodedImage.GetFormatFromExtension(dstImagePath);
		using DecodedImage image = DecodedImage.Load(srcImagePath);
		image.Save(dstImagePath, format, null);
	}

	/// <summary>
	/// Reads the pixel size of an image from its header, without decoding the pixels.
	/// </summary>
	/// <param name="imagePath">Path to an image in any format SkiaSharp reads.</param>
	/// <returns>The width and height in pixels.</returns>
	/// <exception cref="InvalidDataException">The file is missing, unreadable or not an image.</exception>
	public static (int Width, int Height) GetImageSize(string imagePath)
	{
		SkiaSharpNativeLibrary.EnsureResolver();
		using SKCodec codec = SKCodec.Create(imagePath, out SKCodecResult result);
		if (result != SKCodecResult.Success)
		{
			throw new InvalidDataException($"Unable to read image {imagePath}: {result}");
		}
		return (codec.Info.Width, codec.Info.Height);
	}

	/// <summary>
	/// Shrinks an image in place to the given width, keeping its aspect ratio and format, if it's wider than that.
	/// </summary>
	/// <returns>True if the image was resized</returns>
	/// <exception cref="NotSupportedException">The image's extension isn't .jpg, .jpeg, .png or .webp.</exception>
	public static bool ResizeImageToMaxWidth(string imagePath, int maxWidth)
	{
		SKEncodedImageFormat format = DecodedImage.GetFormatFromExtension(imagePath);
		using DecodedImage image = DecodedImage.Load(imagePath);
		if (image.Width <= maxWidth)
		{
			return false;
		}
		image.Resize(maxWidth, image.HeightForWidth(maxWidth));
		image.Save(imagePath, format, null);
		return true;
	}

	/// <summary>
	/// Writes a lossy animated WebP that loops forever, one frame per image in order, each resized to the given width.
	/// Frames whose aspect ratio differs from the first are fitted inside its size on black.
	/// </summary>
	public static void SaveImagesAsAnimatedWebP(IEnumerable<string> framePaths, string outputPath, int width, TimeSpan frameDuration, int quality)
	{
		List<DecodedImage> frames = [];
		try
		{
			foreach (string framePath in framePaths)
			{
				DecodedImage frame = DecodedImage.Load(framePath);
				frames.Add(frame);
				frame.Resize(width, frame.HeightForWidth(width));
				if (frames.Count > 1)
				{
					frame.FitToCanvas(frames[0].Width, frames[0].Height);
				}
			}
			if (frames.Count == 0)
			{
				throw new ArgumentException("No frames to write", nameof(framePaths));
			}

			SKWebpEncoderFrame[] encoderFrames = new SKWebpEncoderFrame[frames.Count];
			for (int i = 0; i < frames.Count; i++)
			{
				encoderFrames[i] = new SKWebpEncoderFrame(frames[i].Bitmap, frameDuration);
			}
			using MemoryStream stream = new();
			if (!SKWebpEncoder.EncodeAnimated(stream, encoderFrames, new SKWebpEncoderOptions(SKWebpEncoderCompression.Lossy, quality)))
			{
				throw new IOException($"Unable to encode {outputPath} as an animated WebP");
			}
			File.WriteAllBytes(outputPath, stream.ToArray());
		}
		finally
		{
			foreach (DecodedImage frame in frames)
			{
				frame.Dispose();
			}
		}
	}

	/// <summary>
	/// Writes an opaque image of one colour, in the format the path's extension selects.
	/// </summary>
	public static void SaveSolidColorImage(string imagePath, int width, int height, byte red, byte green, byte blue)
	{
		SKEncodedImageFormat format = DecodedImage.GetFormatFromExtension(imagePath);
		using DecodedImage image = DecodedImage.CreateSolidColor(width, height, new SKColor(red, green, blue));
		image.Save(imagePath, format, null);
	}

	private static void ResaveImageScaleAndQuality(string srcImagePath, string dstImagePath, SKEncodedImageFormat format, float scale, int quality)
	{
		using DecodedImage image = DecodedImage.Load(srcImagePath);
		image.Scale(scale);
		image.Save(dstImagePath, format, quality);
	}
}
