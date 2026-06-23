// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealGameSync
{
	/// <summary>
	/// A progress update reported by a background task: an optional status <see cref="Message"/> and a completion
	/// <see cref="Fraction"/> (0-1), or null when the total isn't known up front (e.g. shown as an indeterminate marquee).
	/// </summary>
	readonly struct ProgressUpdate
	{
		public string? Message { get; }
		public double? Fraction { get; }

		public ProgressUpdate(string? message, double? fraction)
		{
			Message = message;
			Fraction = fraction;
		}
	}
}
