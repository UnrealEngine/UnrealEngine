// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Globalization;
using System.Text.Json.Serialization;
using EpicGames.Horde.Storage;

namespace EpicGames.Horde.Tools
{
	/// <summary>
	/// Describes a standalone, external tool hosted and deployed by Horde. Provides basic functionality for performing
	/// gradual roll-out, versioning, etc...
	/// </summary>
	/// <param name="Id">Unique identifier for the tool</param>
	/// <param name="Name">Name of the tool</param>
	/// <param name="Description">Description for the tool</param>
	/// <param name="Category">Category to display the tool in on the dashboard</param>
	/// <param name="Group">Grouping key to control how different tools should be merged on the dashboard</param>
	/// <param name="Platforms">List of platforms that this tool supports, as NET runtime identifiers.</param>
	/// <param name="Deployments">Current deployments of this tool, sorted by time.</param>
	/// <param name="Public">Whether this tool should be exposed for download on a public endpoint without authentication</param>
	/// <param name="Bundled">Whether this tool is bundled with the server</param>
	/// <param name="ShowInUgs">Whether to show this tool for download inside UGS</param>
	/// <param name="ShowInDashboard">Whether to show this tool for download on the dashboard</param>
	/// <param name="ShowInToolbox">Whether to show this tool for download in Unreal Toolbox</param>
	/// <param name="Metadata">Metadata for the tool</param>
	public record class GetToolResponse(ToolId Id, string Name, string Description, string? Category, string? Group, List<string>? Platforms, List<GetToolDeploymentResponse> Deployments, bool Public, bool Bundled, bool ShowInUgs, bool ShowInDashboard, bool ShowInToolbox, Dictionary<string, string>? Metadata = null);

	/// <summary>
	/// Summary for a particular tool.
	/// </summary>
	/// <param name="Id">Unique identifier for the tool</param>
	/// <param name="Name">Name of the tool</param>
	/// <param name="Description">Description for the tool</param>
	/// <param name="Category">Category to display the tool in on the dashboard</param>
	/// <param name="Group">Grouping key to control how different tools should be merged on the dashboard</param>
	/// <param name="Platforms">List of platforms that this tool supports, as NET runtime identifiers.</param>
	/// <param name="Version">Version number of the current deployment of this tool</param>
	/// <param name="DeploymentId">Identifier for the current deployment</param>
	/// <param name="DeploymentState">Current state of the deployment</param>
	/// <param name="DeploymentProgress">Current progress of the deployment</param>
	/// <param name="Bundled">Whether this tool is bundled with the server</param>
	/// <param name="ShowInUgs">Whether to show this tool for download inside UGS</param>
	/// <param name="ShowInDashboard">Whether to show this tool for download on the dashboard</param>
	/// <param name="ShowInToolbox">Whether to show this tool for download in the launcher</param>
	/// <param name="Metadata">Metadata for the tool</param>
	public record class GetToolSummaryResponse(ToolId Id, string Name, string Description, string? Category, string? Group, List<string>? Platforms, string? Version, ToolDeploymentId? DeploymentId, ToolDeploymentState? DeploymentState, double? DeploymentProgress, bool Bundled, bool ShowInUgs, bool ShowInDashboard, bool ShowInToolbox, Dictionary<string, string>? Metadata = null);

	/// <summary>
	/// Response when querying all tools
	/// </summary>
	/// <param name="Tools">List of tools currently available</param>
	public record GetToolsSummaryResponse(List<GetToolSummaryResponse> Tools);

	/// <summary>
	/// Response object describing the deployment of a tool
	/// </summary>
	/// <param name="Id">Identifier for this deployment. A new identifier will be assigned to each created instance, so an identifier corresponds to a unique deployment.</param>
	/// <param name="Version">Descriptive version string for this tool revision</param>
	/// <param name="State">Current state of this deployment</param>
	/// <param name="Progress">Current progress of the deployment</param>
	/// <param name="StartedAt">Last time at which the progress started. Set to null if the deployment was paused.</param>
	/// <param name="Duration">Length of time over which to make the deployment</param>
	/// <param name="RefName">Reference to the deployment data</param>
	/// <param name="Locator">Reference to this tool in Horde Storage</param>
	/// <param name="Preparation">Whether the deployment has finished preparing and can be published. Null from servers which predate preparation, whose deployments are always ready.</param>
	public record GetToolDeploymentResponse(ToolDeploymentId Id, string Version, ToolDeploymentState State, double Progress, DateTime? StartedAt, TimeSpan Duration, RefName RefName, BlobLocator Locator, ToolDeploymentPreparation? Preparation = null)
	{
		/// <summary>
		/// Whether this deployment has finished preparing, and may be published to clients
		/// </summary>
		[JsonIgnore]
		public bool IsReady => (Preparation ?? ToolDeploymentPreparation.Ready) == ToolDeploymentPreparation.Ready;
	}

	/// <summary>
	/// Request for creating a new deployment
	/// </summary>
	/// <param name="Version">Nominal version string for this deployment</param>
	/// <param name="Duration">Number of minutes over which to do the deployment</param>
	/// <param name="CreatePaused">Whether to create the deployment in a paused state</param>
	/// <param name="Content">Handle to a directory node with the content for the deployment</param>
	public record CreateToolDeploymentRequest(string Version, double? Duration, bool? CreatePaused, HashedBlobRefValue Content);

	/// <summary>
	/// Response from creating a deployment
	/// </summary>
	/// <param name="Id">Identifier for the created deployment</param>
	public record CreateToolDeploymentResponse(ToolDeploymentId Id);

	/// <summary>
	/// Current state of a tool's deployment
	/// </summary>
	public enum ToolDeploymentState
	{
		/// <summary>
		/// The deployment is ongoing
		/// </summary>
		Active,

		/// <summary>
		/// The deployment should be paused at its current state
		/// </summary>
		Paused,

		/// <summary>
		/// Deployment of this version is complete
		/// </summary>
		Complete,

		/// <summary>
		/// The deployment has been cancelled.
		/// </summary>
		Cancelled,
	}

	/// <summary>
	/// Whether a deployment has finished the work needed before it can be published. This is separate from
	/// <see cref="ToolDeploymentState"/>, which describes the rollout of a deployment once it is ready.
	/// </summary>
	public enum ToolDeploymentPreparation
	{
		/// <summary>
		/// The deployment was accepted, and is waiting for its archive to be built. It is not visible to clients
		/// selecting a deployment to download. Failed attempts are retried with a backoff.
		/// </summary>
		Pending,

		/// <summary>
		/// The deployment is prepared and may be published
		/// </summary>
		Ready,
	}

	/// <summary>
	/// Update an existing deployment
	/// </summary>
	public class UpdateDeploymentRequest
	{
		/// <summary>
		/// New state for the deployment
		/// </summary>
		public ToolDeploymentState? State { get; set; }
	}

	/// <summary>
	/// Action for a deployment
	/// </summary>
	public enum GetToolAction
	{
		/// <summary>
		/// Query for information about the deployment 
		/// </summary>
		Info,

		/// <summary>
		/// Download the deployment data
		/// </summary>
		Download,

		/// <summary>
		/// Download the deployment data as a zip file
		/// </summary>
		Zip,
	}

	/// <summary>
	/// Archive format for a tool download
	/// </summary>
	[TypeConverter(typeof(ToolDownloadFormatTypeConverter))]
	public enum ToolDownloadFormat
	{
		/// <summary>
		/// Zip archive. Assembled from storage on demand for every request.
		/// </summary>
		Zip = 0,

		/// <summary>
		/// Zstd-compressed tar archive. Assembled once before the deployment is published, so it can be served
		/// directly from the storage backend. Extracts with a standard 'tar --zstd -xf' and can be streamed
		/// straight into an extractor while it downloads.
		/// </summary>
		TarZstd,
	}

	/// <summary>
	/// Allows <see cref="ToolDownloadFormat"/> to be given using conventional file extension spellings, such
	/// as 'tar.zst', in addition to the enum member names. Query string model binding resolves converters
	/// through <see cref="TypeDescriptor"/>, so attaching this to the enum is enough for both to be accepted.
	/// </summary>
	public sealed class ToolDownloadFormatTypeConverter : TypeConverter
	{
		/// <inheritdoc/>
		public override bool CanConvertFrom(ITypeDescriptorContext? context, Type sourceType)
			=> sourceType == typeof(string) || base.CanConvertFrom(context, sourceType);

		/// <inheritdoc/>
		public override object? ConvertFrom(ITypeDescriptorContext? context, CultureInfo? culture, object value)
		{
			if (value is string text)
			{
				switch (text.Trim().ToUpperInvariant())
				{
					case "ZIP":
						return ToolDownloadFormat.Zip;
					case "TAR.ZST":
					case "TARZST":
					case "TAR.ZSTD":
					case "TARZSTD":
						return ToolDownloadFormat.TarZstd;
					default:
						throw new FormatException($"'{text}' is not a valid tool download format. Valid values are 'zip' and 'tar.zst'.");
				}
			}
			return base.ConvertFrom(context, culture, value);
		}

		/// <inheritdoc/>
		public override bool CanConvertTo(ITypeDescriptorContext? context, Type? destinationType)
			=> destinationType == typeof(string) || base.CanConvertTo(context, destinationType);

		/// <inheritdoc/>
		public override object? ConvertTo(ITypeDescriptorContext? context, CultureInfo? culture, object? value, Type destinationType)
		{
			if (destinationType == typeof(string) && value is ToolDownloadFormat format)
			{
				return (format == ToolDownloadFormat.TarZstd) ? "tar.zst" : "zip";
			}
			return base.ConvertTo(context, culture, value, destinationType);
		}
	}
};
