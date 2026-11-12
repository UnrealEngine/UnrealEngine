// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using SkiaSharp;

namespace EpicGames.Images.Tests;

[TestClass]
public sealed class ImageUtilsTests
{
	[TestCleanup]
	public void Cleanup()
	{
		Directory.Delete(_tempDir, true);
	}

	[TestMethod]
	public void ConvertImageWritesJpegWithFullResolutionChroma()
	{
		string source = GetPath("source.png");
		string destination = GetPath("converted.jpg");
		TestImages.WritePattern(source, 64, 48);

		ImageUtils.ConvertImage(source, destination);

		Assert.AreEqual(SKEncodedImageFormat.Jpeg, TestImages.GetFormat(destination));
		Assert.AreEqual(0x11, TestImages.GetJpegLumaSampling(destination));
		using SKBitmap converted = TestImages.Read(destination);
		Assert.AreEqual(64, converted.Width);
		Assert.AreEqual(48, converted.Height);
	}

	[TestMethod]
	public void ConvertImageRejectsUnsupportedFormatsWithoutWriting()
	{
		string source = GetPath("source.png");
		string destination = GetPath("converted.bmp");
		TestImages.WritePattern(source, 8, 8);

		Assert.ThrowsExactly<NotSupportedException>(() => ImageUtils.ConvertImage(source, destination));
		Assert.IsFalse(File.Exists(destination));
	}

	[TestMethod]
	public void ResaveImageAsJpgWithScaleAndQualityScalesAndSubsamplesChromaBelowQuality90()
	{
		string source = GetPath("source.png");
		string destination = GetPath("scaled.jpg");
		TestImages.WritePattern(source, 100, 61);

		ImageUtils.ResaveImageAsJpgWithScaleAndQuality(source, destination, 1.0f / 3.0f, 30);

		Assert.AreEqual(0x22, TestImages.GetJpegLumaSampling(destination));
		using SKBitmap scaled = TestImages.Read(destination);
		Assert.AreEqual(33, scaled.Width);
		Assert.AreEqual(20, scaled.Height);
	}

	[TestMethod]
	public void ResaveImageAsJpgWithScaleAndQualityRejectsTruncatedImagesWithoutWriting()
	{
		string source = GetPath("source.png");
		string destination = GetPath("scaled.jpg");
		TestImages.WritePattern(source, 100, 61);
		byte[] data = File.ReadAllBytes(source);
		File.WriteAllBytes(source, data[..(data.Length / 2)]);

		Assert.ThrowsExactly<InvalidDataException>(() => ImageUtils.ResaveImageAsJpgWithScaleAndQuality(source, destination, 1.0f / 3.0f, 30));
		Assert.IsFalse(File.Exists(destination));
	}

	[TestMethod]
	public void ResaveImageAsPngWithScaleAndQualityKeepsEveryPixelAtFullScale()
	{
		string source = GetPath("source.png");
		string destination = GetPath("resaved.png");
		TestImages.WritePattern(source, 40, 30);

		ImageUtils.ResaveImageAsPngWithScaleAndQuality(source, destination, 1.0f, 100);

		using SKBitmap expected = TestImages.Read(source);
		using SKBitmap actual = TestImages.Read(destination);
		CollectionAssert.AreEqual(expected.Pixels, actual.Pixels);
	}

	[TestMethod]
	public void ResaveImageAsPngWithScaleAndQualityWeightsTranslucentColourByAlpha()
	{
		string source = GetPath("source.png");
		string destination = GetPath("scaled.png");
		TestImages.WritePixels(source, 2, 1, SKColors.Red, new SKColor(0, 0, 0, 0));

		ImageUtils.ResaveImageAsPngWithScaleAndQuality(source, destination, 0.5f, 100);

		// Averaging without weighting by alpha would mix in the transparent pixel's black and give a dark red.
		using SKBitmap scaled = TestImages.Read(destination);
		Assert.AreEqual(1, scaled.Width);
		Assert.AreEqual(1, scaled.Height);
		SKColor pixel = scaled.GetPixel(0, 0);
		Assert.IsTrue(pixel.Red >= 250 && pixel.Green == 0 && pixel.Blue == 0, $"Expected red, got {pixel}");
		Assert.IsTrue(Math.Abs(pixel.Alpha - 128) <= 2, $"Expected half alpha, got {pixel}");
	}

	[TestMethod]
	public void GetImageSizeReadsWidthAndHeight()
	{
		string path = GetPath("image.png");
		TestImages.WritePattern(path, 64, 48);

		Assert.AreEqual((64, 48), ImageUtils.GetImageSize(path));
	}

	[TestMethod]
	public void GetImageSizeRejectsMissingAndNonImageFiles()
	{
		string text = GetPath("text.png");
		File.WriteAllText(text, "not an image");

		Assert.ThrowsExactly<InvalidDataException>(() => ImageUtils.GetImageSize(GetPath("missing.png")));
		Assert.ThrowsExactly<InvalidDataException>(() => ImageUtils.GetImageSize(text));
	}

	[TestMethod]
	public void ResizeImageToMaxWidthOnlyShrinksWiderImages()
	{
		string path = GetPath("image.png");
		TestImages.WritePattern(path, 200, 100);

		Assert.IsFalse(ImageUtils.ResizeImageToMaxWidth(path, 300));
		Assert.IsTrue(ImageUtils.ResizeImageToMaxWidth(path, 50));

		using SKBitmap resized = TestImages.Read(path);
		Assert.AreEqual(50, resized.Width);
		Assert.AreEqual(25, resized.Height);
	}

	[TestMethod]
	public void SaveImagesAsAnimatedWebPWritesOneLoopingFramePerImage()
	{
		// Each frame differs, since the encoder merges identical consecutive frames into one longer frame.
		string[] frames = [GetPath("0.png"), GetPath("1.png"), GetPath("2.png")];
		ImageUtils.SaveSolidColorImage(frames[0], 64, 32, 255, 0, 0);
		ImageUtils.SaveSolidColorImage(frames[1], 64, 32, 0, 255, 0);
		ImageUtils.SaveSolidColorImage(frames[2], 32, 32, 0, 0, 255);
		string destination = GetPath("animation.webp");

		ImageUtils.SaveImagesAsAnimatedWebP(frames, destination, 32, TimeSpan.FromSeconds(1), 90);

		using SKCodec codec = SKCodec.Create(destination);
		Assert.AreEqual(SKEncodedImageFormat.Webp, codec.EncodedFormat);
		Assert.AreEqual(32, codec.Info.Width);
		Assert.AreEqual(16, codec.Info.Height);
		Assert.AreEqual(3, codec.FrameCount);
		Assert.AreEqual(-1, codec.RepetitionCount, "The animation should loop forever");
		foreach (SKCodecFrameInfo frame in codec.FrameInfo)
		{
			Assert.AreEqual(1000, frame.Duration);
		}
	}

	// MSTest creates an instance per test, so each test gets its own directory.
	private readonly string _tempDir = Directory.CreateTempSubdirectory("ImageUtilsTests").FullName;

	private string GetPath(string name) => Path.Combine(_tempDir, name);
}
