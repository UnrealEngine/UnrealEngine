// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Management;
using System.Runtime.Versioning;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;

#nullable enable

namespace UnrealGameSync
{
	internal enum GpuVendor
	{
		Nvidia,
		Amd,
		Intel,
	}

	// Reads SuggestedDriverVersion entries from BaseHardware.ini's [GPU_<vendor> Windows] sections
	// and emits synthetic SdkInfo config strings (Category="Windows") that the existing
	// SdkInfoWindow renders alongside the other Windows SDK entries.
	//
	// Format produced (Windows category, appended to whatever the project's SdkInfo already defines):
	//   Suggested GPU Driver version(s):                                        (header row)
	//         NVIDIA - <ver>                                          [Install]
	//         AMD - <ver>                                             [Install]
	//         Intel - <ver>                                           [Install]
	//               Installed: <ver>                                            (only for the detected vendor)
	//
	// "**...**" inside a Description marks a bold span; "[ok]" / "[bad]" inside that span paint it
	// green / red respectively. See SdkInfoWindow.ParseDescriptionSegments.
	public static class GpuDriverInfo
	{
		static readonly (GpuVendor Vendor, string Display, string IniToken, string DownloadUrl)[] s_vendors =
		{
			(GpuVendor.Nvidia, "NVIDIA", "GPU_NVIDIA", "https://www.nvidia.com/Download/index.aspx"),
			(GpuVendor.Amd, "AMD", "GPU_AMD", "https://www.amd.com/en/support/download/drivers.html"),
			(GpuVendor.Intel, "Intel", "GPU_Intel", "https://www.intel.com/content/www/us/en/support/detect.html"),
		};

		// Six-space indent for vendor rows; twelve-space indent for the detected-installed sub-row beneath them.
		const string VendorIndent = "      ";
		const string InstalledIndent = "            ";

		// OS categories matched to BaseHardware.ini section suffixes. The first column is the SDK Info
		// Category (which groups the rows in the window); the second is the suffix used in the INI
		// section name (e.g. "[GPU_NVIDIA Windows]" -> "Windows"). UGS only runs on Windows, so we
		// only surface the Windows rows here - Linux developers use the UGS CLI, which has its own
		// surfaces.
		static readonly (string CategoryName, string IniSuffix, bool IsCurrentOs)[] s_osCategories =
		{
			("Windows", "Windows", true),
		};

		public static string[] CollectSdkInfoEntries(DirectoryReference branchDir, ILogger logger)
		{
			ConfigFile? hardwareConfig = TryLoadBaseHardwareConfig(branchDir, logger);
			if (hardwareConfig == null)
			{
				return Array.Empty<string>();
			}

			List<DetectedGpu> detected = GetInstalledGpus(logger);

			List<string> entries = new List<string>();

			foreach ((string categoryName, string iniSuffix, bool isCurrentOs) in s_osCategories)
			{
				List<string> vendorLines = new List<string>();

				foreach ((GpuVendor vendor, string display, string token, string downloadUrl) in s_vendors)
				{
					ConfigSection? section = hardwareConfig.FindSection($"{token} {iniSuffix}");
					if (section == null)
					{
						continue;
					}

					string? suggested = ParseSuggestedVersion(section.GetValue("SuggestedDriverVersion"));
					if (String.IsNullOrEmpty(suggested))
					{
						continue;
					}

					vendorLines.Add(BuildSdkInfoString(
						uniqueId: $"GpuDriver_{categoryName}_{token}",
						category: categoryName,
						description: $"{VendorIndent}{display} - {suggested}",
						installUrl: downloadUrl));

					if (isCurrentOs)
					{
						DetectedGpu? gpu = detected.FirstOrDefault(g => g.Vendor == vendor);
						if (gpu != null)
						{
							List<(DateTime Date, bool AdapterSpecific)> denyThresholds = ParseDenyDateThresholds(section.GetValues("DriverDenyList", Array.Empty<string>()));
							List<string> pinnedVersions = ParsePinnedVersions(section.GetValues("SuggestedDriverList", Array.Empty<string>()));
							string installedDisplay = FormatInstalled(vendor, gpu, suggested, pinnedVersions, denyThresholds);
							vendorLines.Add(BuildSdkInfoString(
								uniqueId: $"GpuDriver_{categoryName}_{token}_Installed",
								category: categoryName,
								description: $"{InstalledIndent}{installedDisplay}",
								installUrl: null));
						}
					}
				}

				if (vendorLines.Count > 0)
				{
					entries.Add(BuildSdkInfoString(
						uniqueId: $"GpuDriver_{categoryName}_Header",
						category: categoryName,
						description: "Suggested GPU Driver version(s):",
						installUrl: null));
					entries.AddRange(vendorLines);
				}
			}

			return entries.ToArray();
		}

		// Detection result for this process. The adapters installed in a machine don't change while UGS is running,
		// and the WMI query is effectively the whole cost of collecting these entries, so it is done once. The INI
		// is deliberately left out of this: it is re-read on every call so that tabs on different streams show
		// their own suggested versions.
		static readonly object s_installedGpusLock = new object();
		static List<DetectedGpu>? s_installedGpus;

		/// <summary>
		/// The GPUs present in this machine, detected once per process. Reached from both the UI thread and the
		/// pre-warm below, so the lock is what guarantees a single detection: a caller arriving mid-detection waits
		/// for the result it would have had to compute anyway.
		/// </summary>
		static List<DetectedGpu> GetInstalledGpus(ILogger logger)
		{
			lock (s_installedGpusLock)
			{
				if (s_installedGpus != null)
				{
					return s_installedGpus;
				}

				if (!OperatingSystem.IsWindows())
				{
					s_installedGpus = new List<DetectedGpu>();
					return s_installedGpus;
				}

				// Null means the query itself failed, as opposed to a machine with no recognised GPU. Don't cache
				// that: a transient WMI failure would otherwise leave SDK Info permanently empty for the rest of
				// the session, where before caching every open got a fresh attempt. Returning empty keeps the
				// window usable and the next open retries.
				List<DetectedGpu>? detected = EnumerateInstalledGpusWindows(logger);
				if (detected == null)
				{
					return new List<DetectedGpu>();
				}

				s_installedGpus = detected;
				return s_installedGpus;
			}
		}

		/// <summary>
		/// Starts GPU detection on a background thread so that opening SDK Info never waits for it. Measured at
		/// ~87ms on a healthy machine, but it is a WMI query: on constrained hardware, or where the WMI service is
		/// slow, it can take considerably longer, and that would otherwise freeze the window on first open.
		///
		/// Safe to call repeatedly - after the first detection this does nothing. Failures are already swallowed
		/// inside the enumeration, which returns an empty list, so nothing can escape onto the thread pool.
		/// </summary>
		public static void BeginPrewarm(ILogger logger)
		{
			// One background detection per process, however many tabs call this. Without the interlock, several
			// tabs opening together would each queue a thread that then simply waited on the lock.
			if (Interlocked.Exchange(ref s_prewarmStarted, 1) != 0)
			{
				return;
			}

			Task.Run(() => GetInstalledGpus(logger));
		}

		static int s_prewarmStarted;

		/// <summary>
		/// Builds the "Installed:" row. BaseHardware.ini can pin older adapters to an earlier driver than the section-wide
		/// suggestion, keyed on AdapterGeneration, but UGS can't tell which generation is installed - UE reads that from
		/// the vendor SDKs when the RHI starts. So the verdict only claims what holds for every generation: [ok] when the
		/// driver is current for all of them, [bad] when it is out of date for all of them, and no verdict in between.
		/// </summary>
		static string FormatInstalled(GpuVendor vendor, DetectedGpu gpu, string suggested, List<string> pinnedVersions, List<(DateTime Date, bool AdapterSpecific)> denyDateThresholds)
		{
			switch (vendor)
			{
				case GpuVendor.Nvidia:
				case GpuVendor.Intel:
				{
					// NVIDIA is the only vendor whose public version differs from the one Windows reports: Windows
					// gives 32.0.15.7270 where the number everyone quotes is 572.70, and BaseHardware.ini is
					// written in that public form. Intel states its suggested version as the full driver version,
					// exactly as Windows reports it, so it is compared as-is - converting it would compare
					// "101.8509" against "32.0.101.8509" and pass every Intel driver as current.
					string? comparable = (vendor == GpuVendor.Nvidia)
						? ToMarketingVersion(gpu.RawDriverVersion)
						: gpu.RawDriverVersion;
					string version = comparable ?? gpu.RawDriverVersion;

					// Pinned versions are written in the same form as the section-wide suggestion, so they compare
					// directly. A driver string that wouldn't convert means nothing was compared, so gets no verdict.
					string oldestSuggested = pinnedVersions.Append(suggested).Aggregate((a, b) => CompareDottedVersions(a, b) <= 0 ? a : b);
					bool? ok = null;
					if (comparable != null && CompareDottedVersions(comparable, suggested) >= 0)
					{
						ok = true;
					}
					else if (comparable != null && CompareDottedVersions(comparable, oldestSuggested) < 0)
					{
						ok = false;
					}
					string tag = ok switch { true => "[ok]", false => "[bad]", _ => "" };
					return $"Installed: **{tag}{version}**";
				}
				default: // AMD: status from DriverDate against the "<DATE" thresholds in the deny list.
				{
					// Newer than every threshold passes them all whatever the adapter, but only a threshold that applies
					// to every adapter can fail one. Today AMD's only date rule is generation-specific, so an old AMD
					// driver gets no verdict rather than a red one that may be wrong for an older card.
					DateTime newest = denyDateThresholds.Select(x => x.Date).DefaultIfEmpty().Max();
					DateTime newestUniversal = denyDateThresholds.Where(x => !x.AdapterSpecific).Select(x => x.Date).DefaultIfEmpty().Max();

					bool? ok = null;
					if (gpu.DriverDate.HasValue && newest != default && gpu.DriverDate.Value >= newest)
					{
						ok = true;
					}
					else if (gpu.DriverDate.HasValue && newestUniversal != default && gpu.DriverDate.Value < newestUniversal)
					{
						ok = false;
					}

					string tag = ok switch { true => "[ok]", false => "[bad]", _ => "" };
					string raw = $"**{tag}{gpu.RawDriverVersion}**";
					if (gpu.DriverDate.HasValue)
					{
						return $"Installed: {raw}, dated {gpu.DriverDate.Value.ToString("yyyy-MM-dd", CultureInfo.InvariantCulture)}";
					}
					return $"Installed: {raw}";
				}
			}
		}

		static string BuildSdkInfoString(string uniqueId, string category, string description, string? installUrl)
		{
			List<string> pairs = new List<string>
			{
				$"Category={Quote(category)}",
				$"UniqueId={Quote(uniqueId)}",
				$"Description={Quote(description)}",
			};

			if (!String.IsNullOrEmpty(installUrl))
			{
				// Generic-action form (value starts with '(') so SdkInfoWindow doesn't apply Install's auto-Browse side-effect.
				pairs.Add($"Install=(Program={Quote("explorer.exe")}, Args={Quote(installUrl)})");
			}

			return "(" + String.Join(", ", pairs) + ")";
		}

		static string Quote(string value)
		{
			string escaped = value.Replace("\\", "\\\\", StringComparison.Ordinal).Replace("\"", "\\\"", StringComparison.Ordinal);
			return "\"" + escaped + "\"";
		}

		static ConfigFile? TryLoadBaseHardwareConfig(DirectoryReference branchDir, ILogger logger)
		{
			FileReference iniPath = FileReference.Combine(branchDir, "Engine", "Config", "BaseHardware.ini");
			ConfigFile config = new ConfigFile();
			try
			{
				if (!config.TryLoad(iniPath, logger))
				{
					logger.LogDebug("BaseHardware.ini not found at {Path}; GPU driver info will be unavailable.", iniPath);
					return null;
				}
			}
			catch (Exception ex)
			{
				logger.LogDebug(ex, "Failed to load BaseHardware.ini at {Path}", iniPath);
				return null;
			}
			return config;
		}

		static string? ParseSuggestedVersion(string? raw)
		{
			if (String.IsNullOrEmpty(raw))
			{
				return null;
			}

			// Multiple values appended via "+SuggestedDriverVersion=" are joined with \n by ConfigSection.
			// Each entry may be "X.Y" or "X.Y;RHI". Prefer the entry without an RHI tag.
			string[] candidates = raw.Split('\n', StringSplitOptions.RemoveEmptyEntries);
			string? fallback = null;
			foreach (string candidate in candidates)
			{
				string stripped = StripQuotes(candidate.Trim());
				int semi = stripped.IndexOf(';', StringComparison.Ordinal);
				if (semi < 0)
				{
					return stripped;
				}
				fallback ??= stripped.Substring(0, semi).Trim();
			}
			return fallback;
		}

		static string StripQuotes(string s)
		{
			if (s.Length >= 2 && s[0] == '"' && s[^1] == '"')
			{
				return s.Substring(1, s.Length - 2);
			}
			return s;
		}

		// Extracts the upper-bound "<DATE" / "<=DATE" thresholds from DriverDenyList entries, noting which only apply to
		// particular adapter generations. The AMD status check uses these. Other deny-list variants (DriverVersion=...,
		// RHI=..., etc.) aren't surfaced today.
		static List<(DateTime Date, bool AdapterSpecific)> ParseDenyDateThresholds(string[] entries)
		{
			List<(DateTime Date, bool AdapterSpecific)> result = new List<(DateTime Date, bool AdapterSpecific)>();
			foreach (string entry in entries)
			{
				if (String.IsNullOrWhiteSpace(entry))
				{
					continue;
				}
				ConfigObject denyEntry = new ConfigObject(entry);
				string? rawDate = denyEntry.GetValue("DriverDate");
				if (String.IsNullOrEmpty(rawDate) || rawDate[0] != '<')
				{
					continue;
				}
				bool inclusive = rawDate.Length > 1 && rawDate[1] == '=';
				DateTime? parsed = ParseDriverDate(rawDate.Substring(inclusive ? 2 : 1).Trim());
				if (parsed.HasValue)
				{
					// Stored as the first date that passes, so callers can always compare with >=. "<=DATE" denies
					// DATE itself, so the first passing date is the day after.
					DateTime firstPassingDate = inclusive ? parsed.Value.AddDays(1) : parsed.Value;
					result.Add((firstPassingDate, !String.IsNullOrEmpty(denyEntry.GetValue("AdapterGeneration"))));
				}
			}
			return result;
		}

		// The DriverVersion of each SuggestedDriverList entry - the earlier drivers older adapters are pinned to.
		static List<string> ParsePinnedVersions(string[] entries)
		{
			List<string> result = new List<string>();
			foreach (string entry in entries)
			{
				string? version = String.IsNullOrWhiteSpace(entry) ? null : new ConfigObject(entry).GetValue("DriverVersion");
				if (!String.IsNullOrEmpty(version))
				{
					result.Add(version);
				}
			}
			return result;
		}

		// Compares two dotted version strings as tuples of integers, padding the shorter side with zeros.
		static int CompareDottedVersions(string a, string b)
		{
			string[] pa = a.Split('.');
			string[] pb = b.Split('.');
			int len = Math.Max(pa.Length, pb.Length);
			for (int i = 0; i < len; i++)
			{
				int va = i < pa.Length && Int32.TryParse(pa[i], out int x) ? x : 0;
				int vb = i < pb.Length && Int32.TryParse(pb[i], out int y) ? y : 0;
				if (va != vb)
				{
					return va < vb ? -1 : 1;
				}
			}
			return 0;
		}

		sealed record DetectedGpu(GpuVendor Vendor, string Name, string RawDriverVersion, DateTime? DriverDate);

		// Enumerates the GPUs actually present in the machine.
		//
		// This deliberately uses Win32_VideoController rather than reading the display adapter registry
		// class key directly. That class key is a driver *install history*: Windows keeps a subkey for
		// hardware that has since been removed, and also leaves duplicate subkeys behind after a driver
		// reinstall. Reading it directly reports GPUs the machine no longer has - e.g. a machine whose
		// card was swapped from NVIDIA to AMD still lists the old NVIDIA adapter, so UGS would claim an
		// NVIDIA driver was installed and flag it as out of date. Win32_VideoController only reports
		// adapters that are currently present, which removes both the stale and the duplicate entries.
		[SupportedOSPlatform("windows")]
		static List<DetectedGpu>? EnumerateInstalledGpusWindows(ILogger logger)
		{
			List<DetectedGpu> result = new List<DetectedGpu>();

			try
			{
				using ManagementObjectSearcher searcher = new ManagementObjectSearcher(
					"SELECT Name, AdapterCompatibility, DriverVersion, DriverDate FROM Win32_VideoController");
				using ManagementObjectCollection controllers = searcher.Get();

				foreach (ManagementBaseObject controller in controllers)
				{
					using (controller)
					{
						string? name = controller["Name"] as string;
						string? vendorName = controller["AdapterCompatibility"] as string;
						string? driverVersion = controller["DriverVersion"] as string;

						if (String.IsNullOrEmpty(name) || String.IsNullOrEmpty(driverVersion))
						{
							continue;
						}

						GpuVendor? vendor = ClassifyVendor(vendorName, name);
						if (vendor == null)
						{
							// Virtual and remote-desktop adapters land here (e.g. Parsec, RDP), which is intended.
							logger.LogDebug("Ignoring display adapter {Name} ({Vendor}); not a known GPU vendor.", name, vendorName);
							continue;
						}

						result.Add(new DetectedGpu(vendor.Value, name, driverVersion, ParseCimDriverDate(controller["DriverDate"] as string)));
					}
				}
			}
			catch (Exception ex)
			{
				// Null rather than an empty list, so the caller can tell a failed query apart from a machine that
				// genuinely has no recognised GPU, and so a transient failure isn't cached for the whole session.
				// Warning rather than Debug: the default logging filter drops Debug before it reaches the log,
				// which would leave a silently empty SDK Info block with nothing to diagnose it by.
				logger.LogWarning(ex, "Failed to enumerate video controllers; GPU driver info will be unavailable.");
				return null;
			}

			LogStaleRegistryAdapters(result, logger);
			return result;
		}

		// Diagnostic only. Reports display adapter registry entries that no longer match a present device,
		// which is what accumulates when someone swaps a GPU. These entries are harmless in themselves, so
		// there is deliberately no user-facing warning - but when a report comes in about GPU driver info
		// looking wrong, this makes it obvious from the log whether stale hardware was in play.
		[SupportedOSPlatform("windows")]
		static void LogStaleRegistryAdapters(List<DetectedGpu> present, ILogger logger)
		{
			const string classKey = @"SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}";

			try
			{
				using RegistryKey? root = Registry.LocalMachine.OpenSubKey(classKey);
				if (root == null)
				{
					return;
				}

				foreach (string subName in root.GetSubKeyNames())
				{
					// Subkey names for adapters are 4-digit numerics ("0000", "0001", ...).
					if (subName.Length != 4 || !subName.All(Char.IsDigit))
					{
						continue;
					}

					using RegistryKey? sub = root.OpenSubKey(subName);
					string? desc = sub?.GetValue("DriverDesc") as string;
					if (String.IsNullOrEmpty(desc))
					{
						continue;
					}

					if (ClassifyVendor(sub!.GetValue("ProviderName") as string, desc) != null
						&& !present.Any(g => String.Equals(g.Name, desc, StringComparison.OrdinalIgnoreCase)))
					{
						// Information rather than Debug: the default Microsoft.Extensions.Logging filter drops
						// Debug before Serilog sees it, and this line is the one worth having in a bug report.
						logger.LogInformation(
							"Display adapter registry entry {SubKey} ({Desc}, driver {Version}) has no matching present device; ignoring it as stale.",
							subName, desc, sub.GetValue("DriverVersion") as string ?? "unknown");
					}
				}
			}
			catch (Exception ex)
			{
				logger.LogDebug(ex, "Failed to check display adapter registry entries for stale hardware.");
			}
		}

		// Win32_VideoController.DriverDate is a CIM_DATETIME string (e.g. "20260121000000.000000-000"), not the
		// "M-d-yyyy" form the registry uses. Only the leading yyyyMMdd is read: a driver date is a calendar date, and
		// ManagementDateTimeConverter converts it to local time, which west of UTC turns midnight into the previous
		// evening - a day early, and enough to fail a threshold the driver actually meets.
		static DateTime? ParseCimDriverDate(string? value)
		{
			if (value == null || value.Length < 8)
			{
				return null;
			}
			return DateTime.TryParseExact(value.Substring(0, 8), "yyyyMMdd", CultureInfo.InvariantCulture, DateTimeStyles.None, out DateTime date) ? date : null;
		}

		static GpuVendor? ClassifyVendor(string? providerName, string? deviceName)
		{
			string combined = ((providerName ?? "") + " " + (deviceName ?? "")).ToUpperInvariant();
			if (combined.Contains("NVIDIA", StringComparison.Ordinal))
			{
				return GpuVendor.Nvidia;
			}
			if (combined.Contains("ADVANCED MICRO DEVICES", StringComparison.Ordinal)
				|| combined.Contains("AMD", StringComparison.Ordinal))
			{
				return GpuVendor.Amd;
			}
			if (combined.Contains("INTEL", StringComparison.Ordinal))
			{
				return GpuVendor.Intel;
			}
			return null;
		}

		/// <summary>
		/// Converts the driver version Windows reports into the version NVIDIA publishes - the last five digits,
		/// so "32.0.15.5612" becomes "556.12". NVIDIA only: Intel and AMD quote the same version Windows does, so
		/// theirs needs no conversion and must not be given one. Returns null if the string isn't the expected
		/// four-field shape.
		/// </summary>
		static string? ToMarketingVersion(string raw)
		{
			string[] parts = raw.Split('.');
			if (parts.Length < 4)
			{
				return null;
			}

			// Windows reports each field as an unpadded integer, so the last field has to be restored to four
			// digits before the two are joined. Without that, "...15.12" joins to "1512" and reads out as
			// "015.12" instead of "500.12", and a perfectly current driver is then flagged as out of date.
			string concat = parts[^2] + parts[^1].PadLeft(4, '0');
			if (concat.Length < 5)
			{
				concat = concat.PadLeft(5, '0');
			}
			string last5 = concat.Substring(concat.Length - 5);
			return $"{last5.Substring(0, 3)}.{last5.Substring(3, 2)}";
		}

		static DateTime? ParseDriverDate(string? value)
		{
			if (String.IsNullOrEmpty(value))
			{
				return null;
			}
			string[] formats = { "M-d-yyyy", "MM-dd-yyyy", "M/d/yyyy", "MM/dd/yyyy" };
			if (DateTime.TryParseExact(value, formats, CultureInfo.InvariantCulture, DateTimeStyles.None, out DateTime parsed))
			{
				return parsed;
			}
			return null;
		}
	}
}
