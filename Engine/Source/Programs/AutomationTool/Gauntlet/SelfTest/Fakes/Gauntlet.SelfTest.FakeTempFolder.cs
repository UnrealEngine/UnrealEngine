// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
