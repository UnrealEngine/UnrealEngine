// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using SkiaSharp;

namespace EpicGames.Images;

/// <summary>
/// Performs a set of operations on an existing image, with 8 bits per channel, so a 16-bit PNG is saved with 8.
/// </summary>
/// <remarks>
/// Sealed because it owns a disposable image and implements Dispose() without an overridable
/// Dispose(bool); a derived type introducing a finalizer would have no way to clean up after itself.
/// </remarks>
public sealed class ImagePipelineBuilder : IDisposable
{
	private static ILogger Logger => Log.Logger;

	private DecodedImage? _image = null;
	private SKEncodedImageFormat? _format = null;
	private int? _quality = null;

	/// <summary>
	/// Opens the image to operate on. If it cannot be read, every subsequent operation is a no-op and the
	/// save methods return false.
	/// </summary>
	/// <param name="imagePath">Absolute path of the image to read</param>
	public ImagePipelineBuilder(string imagePath)
	{
		try
		{
			_image = DecodedImage.Load(imagePath);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException)
		{
			Logger.LogError(ex, "Failed to load an image from {Path}", imagePath);
		}
	}

	/// <inheritdoc/>
	public void Dispose()
	{
		_image?.Dispose();
		_image = null;
	}

	/// <summary>
	/// Rotates an image clockwise by a multiple of 90 degrees. Other angles log an error and leave the image unchanged.
	/// </summary>
	/// <param name="degrees">Degrees to rotate the image by</param>
	/// <returns>A reference to <see cref="ImagePipelineBuilder"/></returns>
	public ImagePipelineBuilder Rotate(double degrees)
	{
		try
		{
			_image?.Rotate(degrees);
		}
		catch (Exception ex) when (ex is ArgumentException or InvalidOperationException)
		{
			Logger.LogError(ex, "Unable to rotate the image by {Degrees} degrees", degrees);
		}
		return this;
	}

	/// <summary>
	/// Flips the image vertically. Can be chained with <seealso cref="FlipHorizontally"/>
	/// </summary>
	/// <returns>A reference to <see cref="ImagePipelineBuilder"/></returns>
	public ImagePipelineBuilder FlipVertically()
	{
		_image?.FlipVertically();
		return this;
	}

	/// <summary>
	/// Flips the image horizontally. Can be chained with <seealso cref="FlipVertically"/>
	/// </summary>
	/// <returns>A reference to <see cref="ImagePipelineBuilder"/></returns>
	public ImagePipelineBuilder FlipHorizontally()
	{
		_image?.FlipHorizontally();
		return this;
	}

	/// <summary>
	/// Scales the image's current width and height by the specified value
	/// </summary>
	/// <param name="scale">Value to scale by</param>
	/// <returns>A reference to <see cref="ImagePipelineBuilder"/></returns>
	public ImagePipelineBuilder Scale(float scale)
	{
		if (_image is null)
		{
			return this;
		}

		try
		{
			_image.Scale(scale);
		}
		catch (InvalidOperationException ex)
		{
			Logger.LogError(ex, "Exception encountered when trying to scale the image {Width}x{Height} by {Scale}", _image.Width, _image.Height, scale);
		}
		return this;
	}

	/// <summary>
	/// Adjusts the images compression level for JPEG and PNG images
	/// </summary>
	/// <param name="quality">Compression level quality</param>
	/// <returns>A reference to <see cref="ImagePipelineBuilder"/></returns>
	public ImagePipelineBuilder CompressionLevel(uint quality)
	{
		_quality = (int)quality;

		return this;
	}

	/// <summary>
	/// Saves the image as a JPEG
	/// </summary>
	/// <param name="outputPath">Absolute path of the image output</param>
	/// <returns>True if the image was able to be successfully saved, false otherwise</returns>
	public bool SaveAsJpeg(string outputPath)
	{
		if (_image is null)
		{
			return false;
		}

		_format = SKEncodedImageFormat.Jpeg;
		return Save(outputPath);
	}

	/// <summary>
	/// Saves the image as a PNG
	/// </summary>
	/// <param name="outputPath">Absolute path of the image output</param>
	/// <returns>True if the image was able to be successfully saved, false otherwise</returns>
	public bool SaveAsPng(string outputPath)
	{
		if (_image is null)
		{
			return false;
		}

		_format = SKEncodedImageFormat.Png;
		return Save(outputPath);
	}

	/// <summary>
	/// Saves the image in the format last chosen by <see cref="SaveAsJpeg"/> or <see cref="SaveAsPng"/>, otherwise the
	/// one the output extension selects, otherwise its source format.
	/// </summary>
	/// <param name="outputPath">Absolute path of the image output</param>
	/// <returns>True if the image was able to be successfully saved, false otherwise</returns>
	public bool Save(string outputPath)
	{
		if (_image is null)
		{
			return false;
		}

		try
		{
			SKEncodedImageFormat format = _format ?? (DecodedImage.TryGetFormatFromExtension(outputPath, out SKEncodedImageFormat extensionFormat) ? extensionFormat : _image.SourceFormat);
			_image.Save(outputPath, format, _quality);
			return true;
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or NotSupportedException)
		{
			Logger.LogError(ex, "Failed to save image to {Path}", outputPath);
		}

		return false;
	}
}
