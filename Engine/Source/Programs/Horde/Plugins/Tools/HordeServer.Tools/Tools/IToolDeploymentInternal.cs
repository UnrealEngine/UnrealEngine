// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Tools;

namespace HordeServer.Tools
{
	/// <summary>
	/// Describes a precomputed archive (tar.zst or zip) for a tool deployment, stored as a flat blob so that it
	/// can be served to plain HTTP clients verbatim.
	/// </summary>
	/// <param name="Locator">Locator for the blob</param>
	/// <param name="Length">Length of the blob in bytes</param>
	/// <param name="Hash">Hash of the blob data</param>
	public readonly record struct PrecomputedToolBlob(BlobLocator Locator, long Length, IoHash Hash);

	/// <summary>
	/// Formats of the archives precomputed for each tool deployment
	/// </summary>
	enum ToolArchiveFormat
	{
		/// <summary>
		/// Zstd-compressed tar archive
		/// </summary>
		TarZstd,

		/// <summary>
		/// Zip archive, as served to agents upgrading themselves and to clients downloading a zip
		/// </summary>
		Zip,
	}

	/// <summary>
	/// Identifies a single deployment of a tool. Background work carries these rather than the deployment
	/// itself, so that current state is always re-resolved at the point the work actually runs.
	/// </summary>
	/// <param name="ToolId">The tool that owns the deployment</param>
	/// <param name="DeploymentId">Identifier for the deployment</param>
	readonly record struct ToolDeploymentRef(ToolId ToolId, ToolDeploymentId DeploymentId);

	/// <summary>
	/// Server-side extension of <see cref="IToolDeployment"/>. The precomputed blob is an implementation
	/// detail of how the download endpoints serve a deployment, so it is deliberately not part of the public
	/// interface; clients only ever observe it as a faster download.
	/// </summary>
	interface IToolDeploymentInternal : IToolDeployment
	{
		/// <summary>
		/// Precomputed blob for this deployment. Null on deployments created before precomputed blobs
		/// were introduced, on bundled tools, and on any deployment whose blob could not be created.
		/// </summary>
		PrecomputedToolBlob? PrecomputedBlob { get; }

		/// <summary>
		/// Precomputed zip archive for this deployment. Null on deployments created before precomputed zips were
		/// introduced (until one is backfilled), on bundled tools, and on any deployment whose zip could not be created.
		/// </summary>
		PrecomputedToolBlob? PrecomputedZip { get; }
	}
}
