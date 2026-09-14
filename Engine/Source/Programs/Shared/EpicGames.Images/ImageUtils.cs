// Copyright Epic Games, Inc. All Rights Reserved.

using ImageMagick;

namespace EpicGames.Images
{
	/// <summary>
	/// Rewrites image files at a different scale, format or quality.
	/// </summary>
	public static class ImageUtils
	{
		/// <summary>
		/// Resave an image file as a .jpg file, with the specified quality and scale.
		/// </summary>
		public static void ResaveImageAsJpgWithScaleAndQuality(string srcImagePath, string dstImagePath, float scale, int jpgQuality)
		{
			ResaveImageScaleAndQuality(srcImagePath, dstImagePath, MagickFormat.Jpeg, scale, (uint)jpgQuality);
		}

		/// <summary>
		/// Resave an image file as a .png file, with the specified quality and scale.
		/// </summary>
		public static void ResaveImageAsPngWithScaleAndQuality(string srcImagePath, string dstImagePath, float scale, int pngQuality)
		{
			ResaveImageScaleAndQuality(srcImagePath, dstImagePath, MagickFormat.Png, scale, (uint)pngQuality);
		}

		static void ResaveImageScaleAndQuality(string srcImagePath, string dstImagePath, MagickFormat format, float scale, uint quality)
		{
			using (MagickImage image = new(srcImagePath))
			{
				image.Format = format;
				image.Quality = quality;
				image.Scale((uint)(image.Width * scale), (uint)(image.Height * scale));
				image.Write(dstImagePath);
			}
		}
	}
}
