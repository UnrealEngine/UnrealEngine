// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;

namespace Gauntlet.SelfTest
{
	internal sealed class FakeTempFolder : IDisposable
	{
		public string Path { get; } = System.IO.Path.Combine(System.IO.Path.GetTempPath(), "GauntletFake-" + Guid.NewGuid().ToString("N"));

		public FakeTempFolder()
		{
			Directory.CreateDirectory(Path);
		}

		public void Dispose()
		{
			if (Directory.Exists(Path))
			{
				Directory.Delete(Path, true);
			}
		}
	}
}
