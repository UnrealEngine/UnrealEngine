// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using SkiaSharp;

namespace EpicGames.Images.Tests;

[TestClass]
public sealed class ImagePipelineBuilderTests
{
	[TestCleanup]
	public void Cleanup()
	{
		Directory.Delete(_tempDir, true);
	}

	[TestMethod]
	public void RotateByQuarterTurnMovesPixelsClockwise()
	{
		string path = Path.Combine(_tempDir, "image.png");
		TestImages.WritePixels(path, 2, 1, SKColors.Red, SKColors.Blue);

		using (ImagePipelineBuilder builder = new(path))
		{
			Assert.IsTrue(builder.Rotate(90).Save(path));
		}

		using SKBitmap rotated = TestImages.Read(path);
		Assert.AreEqual(1, rotated.Width);
		Assert.AreEqual(2, rotated.Height);
		Assert.AreEqual(SKColors.Red, rotated.GetPixel(0, 0));
		Assert.AreEqual(SKColors.Blue, rotated.GetPixel(0, 1));
	}

	[TestMethod]
	public void FlipVerticallySwapsRows()
	{
		string path = Path.Combine(_tempDir, "image.png");
		TestImages.WritePixels(path, 1, 3, SKColors.Red, SKColors.Lime, SKColors.Blue);

		using (ImagePipelineBuilder builder = new(path))
		{
			Assert.IsTrue(builder.FlipVertically().Save(path));
		}

		using SKBitmap flipped = TestImages.Read(path);
		Assert.AreEqual(SKColors.Blue, flipped.GetPixel(0, 0));
		Assert.AreEqual(SKColors.Lime, flipped.GetPixel(0, 1));
		Assert.AreEqual(SKColors.Red, flipped.GetPixel(0, 2));
	}

	// MSTest creates an instance per test, so each test gets its own directory.
	private readonly string _tempDir = Directory.CreateTempSubdirectory("ImagePipelineBuilderTests").FullName;
}
