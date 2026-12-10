// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
