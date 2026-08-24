// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	/// <summary>
	/// Source for remote Tool Extension rows.
	/// </summary>
	interface IToolExtensionSource
	{
		/// <summary>
		/// Gets the last cached Tool Extension rows from this source.
		/// </summary>
		IReadOnlyList<ToolExtensionInfo> GetCachedToolExtensions();

		/// <summary>
		/// Gets currently available Tool Extension rows from this source.
		/// </summary>
		Task<IReadOnlyList<ToolExtensionInfo>> GetToolExtensionsAsync(CancellationToken cancellationToken);
	}

	interface IToolExtensionSourceRefreshState
	{
		ToolboxTelemetrySourceKind SourceKind { get; }

		string ExtensionHost { get; }

		bool LastRefreshSucceeded { get; }

		bool LastRefreshUsedCachedResult { get; }

		ToolboxTelemetryErrorKind LastRefreshErrorKind { get; }
	}
}
