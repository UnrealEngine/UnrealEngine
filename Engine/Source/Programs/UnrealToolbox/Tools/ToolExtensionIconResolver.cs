// Copyright Epic Games, Inc. All Rights Reserved.

using System.Runtime.Versioning;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using EpicGames.Core;
using DrawingBitmap = System.Drawing.Bitmap;
using DrawingColor = System.Drawing.Color;
using DrawingIcon = System.Drawing.Icon;
using DrawingImageFormat = System.Drawing.Imaging.ImageFormat;

namespace UnrealToolbox
{
	static class ToolExtensionIconResolver
	{
		static readonly object s_lockObject = new object();
		static readonly Dictionary<string, byte[]?> s_associatedIconCache = new Dictionary<string, byte[]?>(StringComparer.OrdinalIgnoreCase);

		public static Bitmap? TryCreateIcon(ToolExtensionInfo extension, ToolExtensionHostInfo? hostInfo, out bool hasExtensionIcon)
		{
			Bitmap? extensionIcon = TryCreateExtensionIcon(extension);
			hasExtensionIcon = extensionIcon != null;
			if (extensionIcon != null)
			{
				return extensionIcon;
			}

			return TryCreateHostIcon(hostInfo);
		}

		static Bitmap? TryCreateExtensionIcon(ToolExtensionInfo extension)
		{
			string? iconPath = ResolveExtensionIconPath(extension);
			if (iconPath == null)
			{
				return null;
			}

			try
			{
				return new Bitmap(iconPath);
			}
			catch
			{
				return null;
			}
		}

		static string? ResolveExtensionIconPath(ToolExtensionInfo extension)
		{
			if (String.IsNullOrWhiteSpace(extension.Icon) || extension.ToolDir == null || Path.IsPathRooted(extension.Icon))
			{
				return null;
			}

			FileReference iconFile = FileReference.Combine(extension.ToolDir, extension.Icon);
			if (!iconFile.IsUnderDirectory(extension.ToolDir) || !FileReference.Exists(iconFile))
			{
				return null;
			}

			return iconFile.FullName;
		}

		public static Bitmap? TryCreateHostIcon(ToolExtensionHostInfo? hostInfo)
		{
			byte[]? iconBytes = TryCreateHostIconBytes(hostInfo);
			if (iconBytes == null)
			{
				return null;
			}

			return new Bitmap(new MemoryStream(iconBytes));
		}

		public static Bitmap? TryCreateHostFilterIcon(ToolExtensionHostInfo? hostInfo, Color color)
		{
			byte[]? iconBytes = TryCreateHostIconBytes(hostInfo);
			if (iconBytes == null)
			{
				return null;
			}

			byte[]? filterIconBytes = TryCreateMonochromeIconBytes(iconBytes, color);
			return filterIconBytes == null ? null : new Bitmap(new MemoryStream(filterIconBytes));
		}

		static byte[]? TryCreateHostIconBytes(ToolExtensionHostInfo? hostInfo)
		{
			if (hostInfo?.Icon == null)
			{
				return null;
			}

			if (hostInfo.Icon.Type.Equals("file", StringComparison.OrdinalIgnoreCase))
			{
				return TryReadIconFileBytes(hostInfo.Icon.FileName);
			}

			if (hostInfo.Icon.Type.Equals("associatedCommand", StringComparison.OrdinalIgnoreCase))
			{
				if (!OperatingSystem.IsWindows())
				{
					return null;
				}

				foreach (ToolExtensionCommandCandidateDeploySettings command in hostInfo.Icon.Commands.Where(IsCurrentPlatform))
				{
					if (!TryResolveCommandFile(command.FileName, out string? commandFile))
					{
						continue;
					}

					byte[]? iconBytes = GetAssociatedIconBytes(commandFile!);
					if (iconBytes != null)
					{
						return iconBytes;
					}
				}
			}

			return null;
		}

		static byte[]? TryReadIconFileBytes(string? fileName)
		{
			if (String.IsNullOrWhiteSpace(fileName))
			{
				return null;
			}

			try
			{
				string trimmedFileName = Environment.ExpandEnvironmentVariables(fileName.Trim().Trim('"'));
				string fullName = Path.IsPathRooted(trimmedFileName)
					? Path.GetFullPath(trimmedFileName)
					: Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, trimmedFileName));
				if (!File.Exists(fullName))
				{
					return TryReadAvaloniaResourceBytes(trimmedFileName);
				}
				return File.ReadAllBytes(fullName);
			}
			catch
			{
				return TryReadAvaloniaResourceBytes(fileName);
			}
		}

		static byte[]? TryReadAvaloniaResourceBytes(string fileName)
		{
			try
			{
				string resourcePath = fileName.Trim().Trim('"').Replace('\\', '/').TrimStart('/');
				string? assemblyName = typeof(ToolExtensionIconResolver).Assembly.GetName().Name;
				if (String.IsNullOrWhiteSpace(resourcePath) || String.IsNullOrWhiteSpace(assemblyName))
				{
					return null;
				}

				Uri resourceUri = new Uri($"avares://{assemblyName}/{resourcePath}");
				if (!AssetLoader.Exists(resourceUri))
				{
					return null;
				}

				using Stream stream = AssetLoader.Open(resourceUri);
				using MemoryStream memoryStream = new MemoryStream();
				stream.CopyTo(memoryStream);
				return memoryStream.ToArray();
			}
			catch
			{
				return null;
			}
		}

		internal static byte[]? GetAssociatedIconBytes(string fileName)
		{
			lock (s_lockObject)
			{
				if (s_associatedIconCache.TryGetValue(fileName, out byte[]? cachedBytes))
				{
					return cachedBytes;
				}
			}

			byte[]? iconBytes = ExtractAssociatedIconBytes(fileName);
			lock (s_lockObject)
			{
				s_associatedIconCache[fileName] = iconBytes;
			}
			return iconBytes;
		}

		static byte[]? ExtractAssociatedIconBytes(string fileName)
		{
			if (!OperatingSystem.IsWindowsVersionAtLeast(6, 1))
			{
				return null;
			}

			try
			{
				using DrawingIcon? icon = DrawingIcon.ExtractAssociatedIcon(fileName);
				if (icon == null)
				{
					return null;
				}

				using DrawingBitmap bitmap = icon.ToBitmap();
				using MemoryStream stream = new MemoryStream();
				bitmap.Save(stream, DrawingImageFormat.Png);
				return stream.ToArray();
			}
			catch
			{
				return null;
			}
		}

		internal static byte[]? TryCreateMonochromeIconBytes(byte[] iconBytes, Color color)
		{
			if (!OperatingSystem.IsWindowsVersionAtLeast(6, 1))
			{
				return null;
			}

			try
			{
				using MemoryStream inputStream = new MemoryStream(iconBytes);
				using DrawingBitmap inputBitmap = new DrawingBitmap(inputStream);
				using DrawingBitmap outputBitmap = new DrawingBitmap(inputBitmap.Width, inputBitmap.Height, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
				bool removeDarkBackground = ShouldRemoveDarkBackground(inputBitmap);
				for (int y = 0; y < inputBitmap.Height; y++)
				{
					for (int x = 0; x < inputBitmap.Width; x++)
					{
						DrawingColor pixel = inputBitmap.GetPixel(x, y);
						int alpha = removeDarkBackground ? CalculateForegroundAlpha(pixel) : pixel.A;
						outputBitmap.SetPixel(x, y, DrawingColor.FromArgb(alpha, color.R, color.G, color.B));
					}
				}

				using MemoryStream outputStream = new MemoryStream();
				outputBitmap.Save(outputStream, DrawingImageFormat.Png);
				return outputStream.ToArray();
			}
			catch
			{
				return null;
			}
		}

		[SupportedOSPlatform("windows6.1")]
		static bool ShouldRemoveDarkBackground(DrawingBitmap bitmap)
		{
			int visiblePixelCount = 0;
			int darkNeutralPixelCount = 0;
			int foregroundPixelCount = 0;

			for (int y = 0; y < bitmap.Height; y++)
			{
				for (int x = 0; x < bitmap.Width; x++)
				{
					DrawingColor pixel = bitmap.GetPixel(x, y);
					if (pixel.A <= 32)
					{
						continue;
					}

					visiblePixelCount++;
					if (IsDarkNeutralPixel(pixel))
					{
						darkNeutralPixelCount++;
					}
					else if (IsForegroundPixel(pixel))
					{
						foregroundPixelCount++;
					}
				}
			}

			if (visiblePixelCount == 0)
			{
				return false;
			}

			return darkNeutralPixelCount >= visiblePixelCount / 4 && foregroundPixelCount >= Math.Max(1, visiblePixelCount / 100);
		}

		static bool IsDarkNeutralPixel(DrawingColor pixel)
		{
			int maxComponent = Math.Max(pixel.R, Math.Max(pixel.G, pixel.B));
			int minComponent = Math.Min(pixel.R, Math.Min(pixel.G, pixel.B));
			return pixel.A > 32 && maxComponent <= 80 && maxComponent - minComponent <= 24;
		}

		static int CalculateForegroundAlpha(DrawingColor pixel)
		{
			const int BackgroundCutoff = 96;
			const int ForegroundCutoff = 176;
			int intensity = Math.Max(pixel.R, Math.Max(pixel.G, pixel.B));
			int maskAlpha = Math.Clamp((intensity - BackgroundCutoff) * 255 / (ForegroundCutoff - BackgroundCutoff), 0, 255);
			return pixel.A * maskAlpha / 255;
		}

		static bool IsForegroundPixel(DrawingColor pixel)
		{
			int maxComponent = Math.Max(pixel.R, Math.Max(pixel.G, pixel.B));
			int minComponent = Math.Min(pixel.R, Math.Min(pixel.G, pixel.B));
			return pixel.A > 32 && maxComponent >= 80 && maxComponent - minComponent >= 40;
		}

		internal static bool TryResolveCommandFile(string fileName, out string? commandFile)
		{
			commandFile = null;
			if (String.IsNullOrWhiteSpace(fileName))
			{
				return false;
			}

			string trimmedFileName = Environment.ExpandEnvironmentVariables(fileName.Trim().Trim('"'));
			if (Path.IsPathRooted(trimmedFileName) || trimmedFileName.Contains(Path.DirectorySeparatorChar, StringComparison.Ordinal) || trimmedFileName.Contains(Path.AltDirectorySeparatorChar, StringComparison.Ordinal))
			{
				foreach (string candidate in ExpandCommandCandidates(trimmedFileName))
				{
					if (TryUseCommandFile(candidate, out commandFile))
					{
						return true;
					}
				}
				return false;
			}

			foreach (string searchDir in GetPathSearchDirs())
			{
				foreach (string candidateName in ExpandCommandCandidates(trimmedFileName))
				{
					string candidate = Path.Combine(searchDir, candidateName);
					if (TryUseCommandFile(candidate, out commandFile))
					{
						return true;
					}
				}
			}

			return false;
		}

		static bool TryUseCommandFile(string candidate, out string? commandFile)
		{
			commandFile = null;
			try
			{
				string fullPath = Path.GetFullPath(candidate);
				if (!File.Exists(fullPath))
				{
					return false;
				}

				commandFile = fullPath;
				return true;
			}
			catch
			{
				return false;
			}
		}

		static IEnumerable<string> ExpandCommandCandidates(string fileName)
		{
			yield return fileName;

			if (!String.IsNullOrWhiteSpace(Path.GetExtension(fileName)))
			{
				yield break;
			}

			foreach (string extension in GetPathExtensions())
			{
				yield return fileName + extension;
			}
		}

		static IEnumerable<string> GetPathExtensions()
		{
			string? pathExt = Environment.GetEnvironmentVariable("PATHEXT");
			if (String.IsNullOrWhiteSpace(pathExt))
			{
				pathExt = ".COM;.EXE;.BAT;.CMD";
			}

			return pathExt.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
		}

		static IEnumerable<string> GetPathSearchDirs()
		{
			string? path = Environment.GetEnvironmentVariable("PATH");
			if (String.IsNullOrWhiteSpace(path))
			{
				return Array.Empty<string>();
			}

			return path.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
		}

		static bool IsCurrentPlatform(ToolExtensionCommandCandidateDeploySettings command)
		{
			if (String.IsNullOrWhiteSpace(command.Platform))
			{
				return true;
			}
			if (command.Platform.Equals("windows", StringComparison.OrdinalIgnoreCase))
			{
				return OperatingSystem.IsWindows();
			}
			if (command.Platform.Equals("linux", StringComparison.OrdinalIgnoreCase))
			{
				return OperatingSystem.IsLinux();
			}
			if (command.Platform.Equals("macos", StringComparison.OrdinalIgnoreCase) || command.Platform.Equals("osx", StringComparison.OrdinalIgnoreCase))
			{
				return OperatingSystem.IsMacOS();
			}
			return false;
		}
	}
}
