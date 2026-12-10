// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>Formats a byte count as a human-readable size (KB/MB/GB/TB, binary base-1024, Windows convention).</summary>
static class ByteSize
{
	static readonly string[] s_units = { "B", "KB", "MB", "GB", "TB", "PB" };

	public static string Format(long bytes)
	{
		double value = Math.Max(0, bytes);
		int unit = 0;
		while (value >= 1024 && unit < s_units.Length - 1)
		{
			value /= 1024;
			unit++;
		}
		return unit == 0 ? $"{value:0} {s_units[0]}" : $"{value:0.#} {s_units[unit]}";
	}
}

/// <summary>
/// One local drive's usage for the boarding-pass disk-space view: the used/free split and, when the pass supplies an
/// estimated build size, the projected "required" footprint. Pure given its inputs (drive enumeration lives in the
/// view) — the fractions and tooltips are unit-testable. Star <see cref="GridLength"/>s drive the proportional bar.
/// </summary>
sealed class DiskUsageRowViewModel
{
	readonly long _total;
	readonly long _free;
	readonly long? _required;

	public DiskUsageRowViewModel(string drive, long totalBytes, long freeBytes, long? requiredBytes)
	{
		Drive = drive;
		_total = Math.Max(0, totalBytes);
		_free = Math.Clamp(freeBytes, 0, _total);
		_required = requiredBytes is > 0 ? requiredBytes : null;
	}

	public string Drive { get; }

	public long FreeBytes => _free;

	long Used => _total - _free;

	public double UsedFraction => _total == 0 ? 0 : (double)Used / _total;
	public double FreeFraction => _total == 0 ? 0 : (double)_free / _total;

	/// <summary>Clamped to [0,1] for the bar; the tooltip reports the true (possibly &gt;100%) figure.</summary>
	public double RequiredFraction => _total == 0 || _required is null ? 0 : Math.Clamp((double)_required.Value / _total, 0, 1);

	public bool HasRequired => _required is not null;

	// Proportional bar widths (0* renders nothing).
	public GridLength UsedStar => new GridLength(UsedFraction, GridUnitType.Star);
	public GridLength FreeStar => new GridLength(FreeFraction, GridUnitType.Star);
	public GridLength RequiredStar => new GridLength(RequiredFraction, GridUnitType.Star);
	public GridLength RequiredRemainderStar => new GridLength(1 - RequiredFraction, GridUnitType.Star);

	public string UsedTooltip => $"{ByteSize.Format(Used)} used ({Percent(UsedFraction)})";
	public string FreeTooltip => $"{ByteSize.Format(_free)} free ({Percent(FreeFraction)})";

	public string RequiredTooltip
	{
		get
		{
			if (_required is null)
			{
				return "";
			}
			double trueFraction = _total == 0 ? 0 : (double)_required.Value / _total;
			return $"{ByteSize.Format(_required.Value)} required (estimated, {Percent(trueFraction)})";
		}
	}

	static string Percent(double fraction) => $"{fraction * 100:0}%";
}
