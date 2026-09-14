// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using ImageMagick;
using Microsoft.Extensions.Logging;
using System;

#nullable enable

namespace AutomationTool
{
	/// <summary>
	/// Performs a set of operations on an existing image
	/// </summary>
	/// <remarks>
	/// Sealed because it owns a disposable image and implements Dispose() without an overridable
	/// Dispose(bool); a derived type introducing a finalizer would have no way to clean up after itself.
	/// </remarks>
	public sealed class ImagePipelineBuilder : IDisposable
	{
		private static ILogger Logger => Log.Logger;

		private MagickImage? _image = null;

		/// <summary>
		/// Opens the image to operate on. If it cannot be read, every subsequent operation is a no-op and the
		/// save methods return false.
		/// </summary>
		/// <param name="imagePath">Absolute path of the image to read</param>
		public ImagePipelineBuilder(string imagePath)
		{
			try
			{
				_image = new MagickImage(imagePath);
			}
			catch (MagickException ex)
			{
				Logger.LogError(ex, "Failed to create new MagickImage from {Path}", imagePath);
			}
		}

		/// <inheritdoc/>
		public void Dispose()
		{
			_image?.Dispose();
			_image = null;
		}

		/// <summary>
		/// Rotates an image clockwise
		/// </summary>
		/// <param name="degrees">Degrees to rotate the image by</param>
		/// <returns>A reference to <see cref="ImagePipelineBuilder"/></returns>
		public ImagePipelineBuilder Rotate(double degrees)
		{
			_image?.Rotate(degrees);
			return this;
		}

		/// <summary>
		/// Flips the image vertically. Can be chained with <seealso cref="FlipHorizontally"/>
		/// </summary>
		/// <returns>A reference to <see cref="ImagePipelineBuilder"/></returns>
		public ImagePipelineBuilder FlipVertically()
		{
			_image?.Flip();
			return this;
		}

		/// <summary>
		/// Flips the image horizontally. Can be chained with <seealso cref="FlipVertically"/>
		/// </summary>
		/// <returns>A reference to <see cref="ImagePipelineBuilder"/></returns>
		public ImagePipelineBuilder FlipHorizontally()
		{
			_image?.Flop();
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
				_image.Scale((uint)(_image.Width * scale), (uint)(_image.Height * scale));
			}
			catch (MagickException ex)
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
			if (_image is not null)
			{
				_image.Quality = quality;
			}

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

			_image.Format = MagickFormat.Jpeg;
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

			_image.Format = MagickFormat.Png;
			return Save(outputPath);
		}

		/// <summary>
		/// Saves the image using it's current format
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
				_image.Write(outputPath);
				return true;
			}
			catch (MagickException ex)
			{
				Logger.LogError(ex, "Failed to save image to {Path}", outputPath);
			}

			return false;
		}
	}
}
