// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Buffers.Binary;
using System.IO.Pipes;
using System.Security;
using System.Security.Principal;
using System.Text.Json;

namespace UnrealToolbox
{
	// Linked into the CLI so the wire contract does not depend on the desktop UI.
	internal sealed record ToolUpdateRequest(string Operation, string ToolId, string? DeploymentId = null, int[]? WaitPids = null);

	internal sealed record ToolUpdateResponse(bool Ok, string State, string Message, string? ToolId = null,
		string? InstalledVersion = null, string? LatestVersion = null, string? DeploymentId = null, bool UpdateAvailable = false,
		bool? CanInstall = null, string? InstallBlockReason = null);

	internal static class ToolUpdateProtocol
	{
		const int MaximumMessageLength = 32768;
		internal static readonly JsonSerializerOptions JsonOptions = new JsonSerializerOptions(JsonSerializerDefaults.Web)
		{
			RespectRequiredConstructorParameters = true,
			RespectNullableAnnotations = true,
		};

		internal static string GetPipeName()
		{
			if (!OperatingSystem.IsWindows())
			{
				throw new PlatformNotSupportedException("Tool update commands currently require Windows.");
			}
			using WindowsIdentity identity = WindowsIdentity.GetCurrent();
			return GetPipeName(identity.User?.Value);
		}

		internal static string GetPipeName(string? userSid)
		{
			if (String.IsNullOrWhiteSpace(userSid))
			{
				throw new SecurityException("No current Windows user identity.");
			}
			return $"UnrealToolbox.ToolUpdates.v1.{userSid}";
		}

		internal static async Task WriteAsync<T>(Stream stream, T value, CancellationToken cancellationToken)
		{
			byte[] payload = JsonSerializer.SerializeToUtf8Bytes(value, JsonOptions);
			if (payload.Length > MaximumMessageLength)
			{
				throw new InvalidDataException("Tool update message is too large.");
			}
			byte[] header = new byte[4];
			BinaryPrimitives.WriteInt32LittleEndian(header, payload.Length);
			await stream.WriteAsync(header, cancellationToken);
			await stream.WriteAsync(payload, cancellationToken);
			await stream.FlushAsync(cancellationToken);
		}

		internal static async Task<T> ReadAsync<T>(Stream stream, CancellationToken cancellationToken)
		{
			byte[] header = new byte[4];
			await stream.ReadExactlyAsync(header, cancellationToken);
			int length = BinaryPrimitives.ReadInt32LittleEndian(header);
			if (length <= 0 || length > MaximumMessageLength)
			{
				throw new InvalidDataException("Invalid tool update message length.");
			}
			byte[] payload = new byte[length];
			await stream.ReadExactlyAsync(payload, cancellationToken);
			return JsonSerializer.Deserialize<T>(payload, JsonOptions) ?? throw new InvalidDataException("Empty tool update message.");
		}

		internal static Task<ToolUpdateResponse> SendAsync(ToolUpdateRequest request, CancellationToken cancellationToken)
			=> SendAsync(request, GetPipeName(), cancellationToken);

		internal static async Task<ToolUpdateResponse> SendAsync(ToolUpdateRequest request, string pipeName, CancellationToken cancellationToken)
		{
			using NamedPipeClientStream pipe = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut,
				PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
			await pipe.ConnectAsync(cancellationToken);
			await WriteAsync(pipe, request, cancellationToken);
			return await ReadAsync<ToolUpdateResponse>(pipe, cancellationToken);
		}
	}
}
