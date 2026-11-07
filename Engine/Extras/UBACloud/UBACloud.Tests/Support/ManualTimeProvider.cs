// Copyright Epic Games, Inc. All Rights Reserved.

namespace UBACloud.Tests.Support
{
	/// <summary>
	/// Time source whose clock only moves when a test advances it.
	/// </summary>
	public sealed class ManualTimeProvider : TimeProvider
	{
		DateTimeOffset _now;

		/// <summary>
		/// Creates a provider starting at <paramref name="start"/>, or a fixed epoch when omitted.
		/// </summary>
		public ManualTimeProvider(DateTimeOffset? start = null)
		{
			_now = start ?? new DateTimeOffset(2026, 1, 1, 0, 0, 0, TimeSpan.Zero);
		}

		/// <inheritdoc/>
		public override DateTimeOffset GetUtcNow() => _now;

		/// <summary>
		/// Moves the clock forward.
		/// </summary>
		public void Advance(TimeSpan delta) => _now += delta;
	}
}
