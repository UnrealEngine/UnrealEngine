// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Globalization;
using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Tools;
using HordeServer.Server;
using HordeServer.Storage;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Http.Timeouts;
using Microsoft.AspNetCore.Mvc;
using Microsoft.AspNetCore.StaticFiles;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace HordeServer.Tools
{
	/// <summary>
	/// Controller for the /api/v1/tools endpoint
	/// </summary>
	[ApiController]
	[Authorize]
	[Route("[controller]")]
	public class ToolsController : HordeControllerBase
	{
		readonly IToolCollection _toolCollection;

		/// <summary>
		/// Constructor
		/// </summary>
		public ToolsController(IToolCollection toolCollection)
		{
			_toolCollection = toolCollection;
		}

		/// <summary>
		/// Uploads blob data for a new tool deployment.
		/// </summary>
		/// <param name="id">Identifier of the tool to upload</param>
		/// <param name="request">Upload request</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		[HttpPost]
		[Route("/api/v1/tools/{id}/blobs")]
		[RequestTimeout(HttpTimeoutConfig.TransferPolicy)]
		public async Task<ActionResult<WriteBlobResponse>> WriteBlobAsync(ToolId id, WriteBlobRequest request, CancellationToken cancellationToken = default)
		{
			ITool? tool = await _toolCollection.GetAsync(id, cancellationToken);
			if (tool == null)
			{
				return NotFound(id);
			}
			if (!tool.Authorize(ToolAclAction.UploadTool, User))
			{
				return Forbid(ToolAclAction.UploadTool, id);
			}

			if (String.IsNullOrEmpty(request.Prefix))
			{
				request.Prefix = id.ToString();
			}
			else
			{
				request.Prefix = $"{id}/{request.Prefix}";
			}

			IStorageBackend storageBackend = tool.GetStorageBackend();
			return await StorageController.WriteBlobAsync(storageBackend, null, request, cancellationToken);
		}

		/// <summary>
		/// Uploads blob data for a new tool deployment.
		/// </summary>
		/// <param name="id">Identifier of the tool to upload</param>
		/// <param name="locator">Locator for the blob</param>
		/// <param name="request">Upload request</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		[HttpPut]
		[Route("/api/v1/tools/{id}/blobs/{*locator}")]
		[RequestTimeout(HttpTimeoutConfig.TransferPolicy)]
		public async Task<ActionResult<WriteBlobResponse>> WriteBlobAsync(ToolId id, BlobLocator locator, WriteBlobRequest request, CancellationToken cancellationToken = default)
		{
			ITool? tool = await _toolCollection.GetAsync(id, cancellationToken);
			if (tool == null)
			{
				return NotFound(id);
			}
			if (!tool.Authorize(ToolAclAction.UploadTool, User))
			{
				return Forbid(ToolAclAction.UploadTool, id);
			}
			if (!locator.ToString().StartsWith($"{id}/", StringComparison.Ordinal))
			{
				return BadRequest("Tool blobs must start with tool id");
			}

			IStorageBackend storageBackend = tool.GetStorageBackend();
			return await StorageController.WriteBlobAsync(storageBackend, locator, request, cancellationToken);
		}

		/// <summary>
		/// Create a new deployment of the given tool.
		/// </summary>
		/// <remarks>
		/// The deployment is not published until it has been prepared in the background
		/// </remarks>
		/// <returns>Identifier of the new deployment</returns>
		[HttpPost]
		[Route("/api/v1/tools/{id}/deployments")]
		[RequestTimeout(HttpTimeoutConfig.TransferPolicy)]
		public async Task<ActionResult<CreateToolDeploymentResponse>> CreateDeploymentAsync(ToolId id, [FromForm] ToolDeploymentConfig options, [FromForm] IFormFile file, CancellationToken cancellationToken)
		{
			ITool? tool = await _toolCollection.GetAsync(id, cancellationToken);
			if (tool == null)
			{
				return NotFound(id);
			}
			if (!tool.Authorize(ToolAclAction.UploadTool, User))
			{
				return Forbid(ToolAclAction.UploadTool, id);
			}

			try
			{
				using (Stream stream = file.OpenReadStream())
				{
					tool = await tool.CreateDeploymentAsync(options, stream, cancellationToken);
				}
			}
			catch (ToolDeploymentConflictException ex)
			{
				return Conflict(ex);
			}

			if (tool == null)
			{
				return NotFound(id);
			}

			return new CreateToolDeploymentResponse(tool.Deployments[^1].Id);
		}

		/// <summary>
		/// Create a new deployment of the given tool.
		/// </summary>
		/// <remarks>
		/// The deployment is not published until it has been prepared in the background
		/// </remarks>
		[HttpPost]
		[Route("/api/v2/tools/{id}/deployments")]
		public async Task<ActionResult<CreateToolDeploymentResponse>> CreateDeploymentAsync(ToolId id, CreateToolDeploymentRequest request, CancellationToken cancellationToken)
		{
			ITool? tool = await _toolCollection.GetAsync(id, cancellationToken);

			if (tool == null)
			{
				return NotFound(id);
			}
			if (!tool.Authorize(ToolAclAction.UploadTool, User))
			{
				return Forbid(ToolAclAction.UploadTool, id);
			}

			ToolDeploymentConfig options = new ToolDeploymentConfig { Version = request.Version, Duration = TimeSpan.FromMinutes(request.Duration ?? 0.0), CreatePaused = request.CreatePaused ?? false };

			try
			{
				tool = await tool.CreateDeploymentAsync(options, request.Content, cancellationToken);
			}
			catch (ToolDeploymentConflictException ex)
			{
				return Conflict(ex);
			}

			if (tool == null)
			{
				return NotFound(id);
			}

			return new CreateToolDeploymentResponse(tool.Deployments[^1].Id);
		}

		ActionResult Conflict(ToolDeploymentConflictException ex)
			=> Conflict(LogEvent.Create(LogLevel.Error, "{Message}", ex.Message));

		/// <summary>
		/// Updates the state of an active deployment.
		/// </summary>
		[HttpPatch]
		[Route("/api/v1/tools/{id}/deployments/{deploymentId}")]
		public async Task<ActionResult> UpdateDeploymentAsync(ToolId id, ToolDeploymentId deploymentId, [FromBody] UpdateDeploymentRequest request)
		{
			ITool? tool = await _toolCollection.GetAsync(id, HttpContext.RequestAborted);
			if (tool == null)
			{
				return NotFound(id);
			}
			if (!tool.Authorize(ToolAclAction.UploadTool, User))
			{
				return Forbid(ToolAclAction.UploadTool, id);
			}

			IToolDeployment? deployment = tool.Deployments.FirstOrDefault(x => x.Id == deploymentId);
			if (deployment == null)
			{
				return NotFound(deploymentId);
			}

			if (request.State != null)
			{
				try
				{
					deployment = await deployment.UpdateAsync(request.State.Value, HttpContext.RequestAborted);
				}
				catch (ToolDeploymentConflictException ex)
				{
					return Conflict(ex);
				}

				if (request.State != ToolDeploymentState.Cancelled && deployment == null)
				{
					return NotFound(id, deploymentId);
				}
			}
			return Ok();
		}
	}

	/// <summary>
	/// Public methods available without authorization (or with very custom authorization)
	/// </summary>
	[ApiController]
	[TryAuthorize]
	[Tags("Tools")]
	public class PublicToolsController : HordeControllerBase
	{
		/// <summary>
		/// Media type for a zstd-compressed tar archive
		/// </summary>
		const string TarZstdMediaType = "application/zstd";

		/// <summary>
		/// Suggested delay before retrying a request for something which is still being prepared. Only guidance:
		/// preparing a large tool takes minutes, and clients are expected to retry with jitter and a bound.
		/// </summary>
		static readonly TimeSpan s_retryAfter = TimeSpan.FromMinutes(1.0);

		readonly IToolCollection _toolCollection;
		readonly IClock _clock;
		readonly IOptions<ToolsServerConfig> _toolsServerConfig;
		readonly ToolMetrics _metrics;
		readonly Tracer _tracer;

		/// <summary>
		/// Constructor
		/// </summary>
		public PublicToolsController(IToolCollection toolCollection, IClock clock, IOptions<ToolsServerConfig> toolsServerConfig, ToolMetrics metrics, Tracer tracer)
		{
			_toolCollection = toolCollection;
			_clock = clock;
			_toolsServerConfig = toolsServerConfig;
			_metrics = metrics;
			_tracer = tracer;
		}

		/// <summary>
		/// Enumerates all the available tools.
		/// </summary>
		[HttpGet]
		[TryAuthorize]
		[Route("/api/v1/tools")]
		public async Task<ActionResult<GetToolsSummaryResponse>> GetToolsAsync()
		{
			IReadOnlyList<ITool> tools = await _toolCollection.GetAllAsync(HttpContext.RequestAborted);

			List<GetToolSummaryResponse> toolSummaryList = new List<GetToolSummaryResponse>();
			foreach (ITool tool in tools.OrderBy(x => x.Name, StringComparer.Ordinal))
			{
				if (AuthorizeDownload(tool))
				{
					toolSummaryList.Add(CreateGetToolSummaryResponse(tool));
				}
			}

			return new GetToolsSummaryResponse(toolSummaryList);
		}

		static GetToolSummaryResponse CreateGetToolSummaryResponse(ITool tool)
		{
			IToolDeployment? deployment = tool.GetLatestReadyDeployment();
			return new GetToolSummaryResponse(tool.Id, tool.Name, tool.Description, tool.Category, tool.Group, tool.Platforms?.ToList(), deployment?.Version, deployment?.Id, deployment?.State, deployment?.Progress, tool.Bundled, tool.ShowInUgs, tool.ShowInDashboard, tool.ShowInToolbox, new Dictionary<string, string>(tool.Metadata, StringComparer.OrdinalIgnoreCase));
		}

		/// <summary>
		/// Gets information about a particular tool
		/// </summary>
		/// <returns>Information about the registered agent</returns>
		/// <param name="id">The tool identifier</param>
		/// <param name="action">Information about the returned deployment</param>
		/// <param name="format">Archive format to download. Only applies when downloading.</param>
		/// <param name="redirect">Whether the client is willing to be redirected to the storage backend, when downloading a precomputed archive. Defaults to true for tar.zst and false for zip, which existing clients expect as a response body.</param>
		/// <param name="includeUnready">Whether to list deployments which have not finished preparing. Only applies to info requests.</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		[HttpGet]
		[Route("/api/v1/tools/{id}")]
		[RequestTimeout(HttpTimeoutConfig.TransferPolicy)]
		public async Task<ActionResult> GetToolAsync(ToolId id, GetToolAction action = GetToolAction.Info, [FromQuery] ToolDownloadFormat format = ToolDownloadFormat.Zip, [FromQuery] bool? redirect = null, [FromQuery] bool includeUnready = false, CancellationToken cancellationToken = default)
		{
			ITool? tool = await _toolCollection.GetAsync(id, cancellationToken);
			if (tool == null)
			{
				return NotFound(id);
			}
			if (!AuthorizeDownload(tool))
			{
				return Forbid(ToolAclAction.DownloadTool, id);
			}

			if (action == GetToolAction.Info)
			{
				// Clients which predate preparation download the last listed deployment, so deployments which are not
				// ready are only listed for management clients which ask for them
				List<GetToolDeploymentResponse> deploymentResponses = new List<GetToolDeploymentResponse>();
				foreach (IToolDeployment deployment in tool.Deployments.Where(x => includeUnready || x.IsReady()))
				{
					GetToolDeploymentResponse deploymentResponse = await GetDeploymentInfoResponseAsync(tool, deployment, cancellationToken);
					deploymentResponses.Add(deploymentResponse);
				}
				return Ok(CreateGetToolResponse(tool, deploymentResponses));
			}
			else
			{
				if (tool.Deployments.Count == 0)
				{
					return NotFound(LogEvent.Create(LogLevel.Error, "Tool {ToolId} does not currently have any deployments", id));
				}

				// Newer deployments which are still being prepared are skipped, so clients keep getting the
				// previous deployment until the new one is published
				IToolDeployment? deployment = tool.GetLatestReadyDeployment();
				if (deployment == null)
				{
					return DeploymentNotReady(tool, tool.Deployments[^1], format);
				}

				return await GetDeploymentResponseAsync(tool, deployment, action, format, redirect, cancellationToken);
			}
		}

		static GetToolResponse CreateGetToolResponse(ITool tool, List<GetToolDeploymentResponse> deployments)
		{
			return new GetToolResponse(tool.Id, tool.Name, tool.Description, tool.Category, tool.Group, tool.Platforms?.ToList(), deployments, tool.Public, tool.Bundled, tool.ShowInUgs, tool.ShowInDashboard, tool.ShowInToolbox, new Dictionary<string, string>(tool.Metadata, StringComparer.OrdinalIgnoreCase));
		}

		/// <summary>
		/// Finds deployments of a particular tool.
		/// </summary>
		/// <param name="id">The tool identifier</param>
		/// <param name="phase">Value indicating the client's preference for deployment to receive.</param>
		/// <param name="action">Information about the returned deployment</param>
		/// <param name="format">Archive format to download. Only applies when downloading.</param>
		/// <param name="redirect">Whether the client is willing to be redirected to the storage backend, when downloading a precomputed archive. Defaults to true for tar.zst and false for zip, which existing clients expect as a response body.</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Information about the registered agent</returns>
		[HttpGet]
		[Route("/api/v1/tools/{id}/deployments")]
		[RequestTimeout(HttpTimeoutConfig.TransferPolicy)]
		public async Task<ActionResult> FindDeploymentAsync(ToolId id, [FromQuery] double phase = 0.0, [FromQuery] GetToolAction action = GetToolAction.Info, [FromQuery] ToolDownloadFormat format = ToolDownloadFormat.Zip, [FromQuery] bool? redirect = null, CancellationToken cancellationToken = default)
		{
			ITool? tool = await _toolCollection.GetAsync(id, cancellationToken);
			if (tool == null)
			{
				return NotFound(id);
			}
			if (!AuthorizeDownload(tool))
			{
				return Forbid(ToolAclAction.DownloadTool, id);
			}

			IToolDeployment? deployment = tool.GetCurrentDeployment(phase, _clock.UtcNow);
			if (deployment == null)
			{
				if (tool.Deployments.Count > 0)
				{
					return DeploymentNotReady(tool, tool.Deployments[^1], format);
				}
				return NotFound(LogEvent.Create(LogLevel.Error, "Tool {ToolId} does not currently have any deployments", id));
			}

			return await GetDeploymentResponseAsync(tool, deployment, action, format, redirect, cancellationToken);
		}

		/// <summary>
		/// Gets information about a specific tool deployment.
		/// </summary>
		/// <param name="id">The tool identifier</param>
		/// <param name="deploymentId">The deployment identifier</param>
		/// <param name="action">Information about the returned deployment</param>
		/// <param name="format">Archive format to download. Only applies when downloading.</param>
		/// <param name="redirect">Whether the client is willing to be redirected to the storage backend, when downloading a precomputed archive. Defaults to true for tar.zst and false for zip, which existing clients expect as a response body.</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Information about the registered agent</returns>
		[HttpGet]
		[Route("/api/v1/tools/{id}/deployments/{deploymentId}")]
		[RequestTimeout(HttpTimeoutConfig.TransferPolicy)]
		public async Task<ActionResult> GetDeploymentAsync(ToolId id, ToolDeploymentId deploymentId, [FromQuery] GetToolAction action = GetToolAction.Info, [FromQuery] ToolDownloadFormat format = ToolDownloadFormat.Zip, [FromQuery] bool? redirect = null, CancellationToken cancellationToken = default)
		{
			ITool? tool = await _toolCollection.GetAsync(id, cancellationToken);
			if (tool == null)
			{
				return NotFound(id);
			}
			if (!AuthorizeDownload(tool))
			{
				return Forbid(ToolAclAction.DownloadTool, id);
			}

			IToolDeployment? deployment = tool.Deployments.FirstOrDefault(x => x.Id == deploymentId);
			if (deployment == null)
			{
				return NotFound(id, deploymentId);
			}

			return await GetDeploymentResponseAsync(tool, deployment, action, format, redirect, cancellationToken);
		}

		private async Task<ActionResult> GetDeploymentResponseAsync(ITool tool, IToolDeployment deployment, GetToolAction action, ToolDownloadFormat format, bool? redirect, CancellationToken cancellationToken)
		{
			if (action == GetToolAction.Info)
			{
				GetToolDeploymentResponse response = await GetDeploymentInfoResponseAsync(tool, deployment, cancellationToken);
				return Ok(response);
			}

			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(PublicToolsController)}.Download");
			span.SetAttribute("horde.tool.id", tool.Id.ToString());
			span.SetAttribute("horde.tool.deployment_id", deployment.Id.ToString());
			span.SetAttribute("horde.tool.format", format.ToString());

			// Asking for a specific deployment by id must not bypass publication. Answer before opening anything,
			// so that a client polling for a deployment costs nothing but a document read.
			if (!deployment.IsReady())
			{
				return DeploymentNotReady(tool, deployment, format);
			}

			if (format == ToolDownloadFormat.TarZstd)
			{
				return await GetTarZstdResponseAsync(tool, deployment, redirect ?? true, cancellationToken);
			}

			IStorageNamespace client = tool.GetStorageNamespace();
			IHashedBlobRef<DirectoryNode> nodeRef = await client.ReadRefAsync<DirectoryNode>(deployment.RefName, DateTime.UtcNow - TimeSpan.FromDays(2.0), cancellationToken: cancellationToken);

			// If we weren't specifically asked for a zip, see if this download is a single file. If it is, allow downloading it directory.
			if (action != GetToolAction.Zip)
			{
				DirectoryNode node = await nodeRef.ReadBlobAsync(cancellationToken);
				if (node.Directories.Count == 0 && node.Files.Count == 1)
				{
					FileEntry entry = node.Files.First();

					string? contentType;
					if (!new FileExtensionContentTypeProvider().TryGetContentType(entry.Name.ToString(), out contentType))
					{
						contentType = "application/octet-stream";
					}

					Response.Headers.ContentLength = entry.Length;

					Stream fileStream = entry.OpenAsStream();
					_metrics.RecordDownload("file", ToolDownloadOutcome.Streamed);
					return new FileStreamResult(fileStream, contentType) { FileDownloadName = entry.Name.ToString() };
				}
			}

			string fileName = $"{tool.Id}-{deployment.Version}.zip";

			// Serve the precomputed zip where there is one, rather than building it for this request. Bundled tools
			// never have one, and deployments published before precomputed zips are served on the fly until theirs
			// has been backfilled.
			PrecomputedToolBlob? zip = _toolsServerConfig.Value.EnablePrecomputedToolZips ? (deployment as IToolDeploymentInternal)?.PrecomputedZip : null;
			if (zip != null)
			{
				return await GetPrecomputedZipResponseAsync(tool, zip.Value, fileName, redirect ?? false, cancellationToken);
			}

			Stream stream = nodeRef.AsZipStream();
			_metrics.RecordDownload("zip", ToolDownloadOutcome.Assembled);
			return new FileStreamResult(stream, "application/zip") { FileDownloadName = fileName };
		}

		/// <summary>
		/// Returns a deployment's precomputed zip archive.
		/// </summary>
		/// <remarks>
		/// Unlike the tar.zst archive, the zip is only redirected to the storage backend when the client asks for
		/// it explicitly. Zip has always been the default format and has always been returned as the response
		/// body, and clients such as scripts using curl without following redirects rely on that.
		/// </remarks>
		private async Task<ActionResult> GetPrecomputedZipResponseAsync(ITool tool, PrecomputedToolBlob zip, string fileName, bool redirect, CancellationToken cancellationToken)
		{
			IStorageBackend storageBackend = tool.GetStorageBackend();
			if (redirect)
			{
				Uri? redirectUrl = await storageBackend.TryGetBlobReadRedirectAsync(zip.Locator, cancellationToken);
				if (redirectUrl != null)
				{
					_metrics.RecordDownload("zip", ToolDownloadOutcome.Redirected);
					return Redirect(redirectUrl.ToString());
				}
			}

			Response.Headers.ContentLength = zip.Length;

			Stream stream = await storageBackend.OpenBlobAsync(zip.Locator, cancellationToken);
			_metrics.RecordDownload("zip", ToolDownloadOutcome.Streamed);
			return new FileStreamResult(stream, "application/zip") { FileDownloadName = fileName };
		}

		/// <summary>
		/// Returns a deployment as a zstd-compressed tar archive.
		/// </summary>
		/// <remarks>
		/// Unlike the zip path this never falls back to serving a single file directly, because a client asking
		/// for this format is asking for an archive. It also never builds the archive: compressing a large tool
		/// takes minutes of CPU, which is far too much to spend on a request, let alone on concurrent ones. A
		/// deployment without a precomputed archive is reported as unavailable instead.
		/// </remarks>
		private async Task<ActionResult> GetTarZstdResponseAsync(ITool tool, IToolDeployment deployment, bool redirect, CancellationToken cancellationToken)
		{
			string fileName = $"{tool.Id}-{deployment.Version}.tar.zst";

			PrecomputedToolBlob? archive = (deployment as IToolDeploymentInternal)?.PrecomputedBlob;
			if (archive == null)
			{
				// Bundled tools are never given an archive, and nothing builds one while archives are disabled
				if (tool.Bundled || !_toolsServerConfig.Value.EnablePrecomputedToolBlobs)
				{
					_metrics.RecordDownload("tar.zst", ToolDownloadOutcome.Unsupported);
					return StatusCode(StatusCodes.Status406NotAcceptable, LogEvent.Create(LogLevel.Error, "Tool {ToolId} deployment {DeploymentId} cannot be downloaded as tar.zst. Supported formats: {SupportedFormats}", tool.Id, deployment.Id, "zip"));
				}

				// Deployments which predate precomputed archives are still published; their archive is being
				// backfilled in the background
				_metrics.RecordDownload("tar.zst", ToolDownloadOutcome.Unavailable);
				return ServiceUnavailable(LogEvent.Create(LogLevel.Warning, "The tar.zst archive for tool {ToolId} deployment {DeploymentId} is not available yet", tool.Id, deployment.Id));
			}

			IStorageBackend storageBackend = tool.GetStorageBackend();

			// Redirecting costs the server no CPU and no bandwidth. This is the default for this format only:
			// tar.zst downloads have always been redirected, while zip downloads are only redirected on request,
			// so that no existing client sees a change in behaviour.
			if (redirect)
			{
				Uri? redirectUrl = await storageBackend.TryGetBlobReadRedirectAsync(archive.Value.Locator, cancellationToken);
				if (redirectUrl != null)
				{
					_metrics.RecordDownload("tar.zst", ToolDownloadOutcome.Redirected);
					return Redirect(redirectUrl.ToString());
				}
			}

			// The stream returned by the backend cannot seek, so the file result executor leaves the content
			// headers alone and the length set here is what the client sees.
			Response.Headers.ContentLength = archive.Value.Length;

			Stream stream = await storageBackend.OpenBlobAsync(archive.Value.Locator, cancellationToken);
			_metrics.RecordDownload("tar.zst", ToolDownloadOutcome.Streamed);
			return new FileStreamResult(stream, TarZstdMediaType) { FileDownloadName = fileName };
		}

		/// <summary>
		/// Creates a response for a deployment which cannot be downloaded because it has not been prepared yet
		/// </summary>
		ActionResult DeploymentNotReady(ITool tool, IToolDeployment deployment, ToolDownloadFormat format)
		{
			_metrics.RecordDownload((format == ToolDownloadFormat.TarZstd) ? "tar.zst" : "zip", ToolDownloadOutcome.Unavailable);
			return ServiceUnavailable(LogEvent.Create(LogLevel.Warning, "Tool {ToolId} deployment {DeploymentId} is still being prepared ({Preparation})", tool.Id, deployment.Id, deployment.Preparation));
		}

		/// <summary>
		/// Creates a response telling the client to retry the request later. Never cached, since the answer is
		/// expected to change.
		/// </summary>
		ActionResult ServiceUnavailable(LogEvent logEvent)
		{
			Response.Headers.RetryAfter = ((long)s_retryAfter.TotalSeconds).ToString(CultureInfo.InvariantCulture);
			Response.Headers.CacheControl = "no-store";
			return StatusCode(StatusCodes.Status503ServiceUnavailable, logEvent);
		}

		static async Task<GetToolDeploymentResponse> GetDeploymentInfoResponseAsync(ITool tool, IToolDeployment deployment, CancellationToken cancellationToken)
		{
			IStorageNamespace client = tool.GetStorageNamespace();
			IBlobRef rootHandle = await client.ReadRefAsync(deployment.RefName, cancellationToken: cancellationToken);

			return new GetToolDeploymentResponse(deployment.Id, deployment.Version, deployment.State, deployment.Progress, deployment.StartedAt, deployment.Duration, deployment.RefName, rootHandle.GetLocator(), deployment.Preparation);
		}

		/// <summary>
		/// Retrieves blobs for a particular tool
		/// </summary>
		/// <param name="id">Identifier of the tool to retrieve</param>
		/// <param name="locator">The blob locator</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Information about all the artifacts</returns>
		[HttpGet]
		[Route("/api/v1/tools/{id}/blobs/{*locator}")]
		[RequestTimeout(HttpTimeoutConfig.TransferPolicy)]
		public async Task<ActionResult> ReadToolBlobAsync(ToolId id, BlobLocator locator, CancellationToken cancellationToken = default)
		{
			ITool? tool = await _toolCollection.GetAsync(id, cancellationToken);
			if (tool == null)
			{
				return NotFound(id);
			}
			if (!AuthorizeDownload(tool))
			{
				return Forbid(ToolAclAction.DownloadTool, id);
			}

			if (!locator.WithinFolder(tool.Id.Id.Text) && !tool.Bundled)
			{
				return BadRequest("Invalid blob id for tool");
			}

			IStorageBackend storageBackend = tool.GetStorageBackend();
			return await StorageController.ReadBlobInternalAsync(storageBackend, locator, Request.Headers, cancellationToken);
		}

		bool AuthorizeDownload(ITool tool)
		{
			if (!tool.Public)
			{
				if (User.Identity == null || !User.Identity.IsAuthenticated)
				{
					return false;
				}
				if (!tool.Authorize(ToolAclAction.DownloadTool, User))
				{
					return false;
				}
			}
			return true;
		}
	}
}
