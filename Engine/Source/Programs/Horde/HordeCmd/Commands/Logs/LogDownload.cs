// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Logs;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Utilities;
using Microsoft.Extensions.Logging;

namespace Horde.Commands.Logs
{
	enum LogDownloadFormat
	{
		Raw,
		Text,
	}

	[Command("log", "download", "Downloads a log directly from Horde storage")]
	class LogDownload : Command
	{
		[CommandLine("-Id=", Required = true)]
		[Description("Unique identifier for the log")]
		public LogId Id { get; set; }

		[CommandLine("-Output=", Required = true)]
		[Description("File to write. JSON logs are written as JSONL without conversion.")]
		public FileReference Output { get; set; } = null!;

		[CommandLine("-Format=")]
		[Description("Output format: Raw preserves JSONL or text; Text renders structured JSON logs as plain text.")]
		public LogDownloadFormat Format { get; set; } = LogDownloadFormat.Raw;

		readonly IHordeClient _hordeClient;

		public LogDownload(IHordeClient hordeClient)
		{
			_hordeClient = hordeClient;
		}

		public override async Task<int> ExecuteAsync(ILogger logger)
		{
			IStorageNamespace store = _hordeClient.GetStorageNamespace(Id);
			IHashedBlobRef<LogNode>? logRef = await store.TryReadRefAsync<LogNode>(new RefName(Id.ToString()));
			if (logRef == null)
			{
				logger.LogError("Log {LogId} was not found", Id);
				return 1;
			}

			LogNode logNode = await logRef.ReadBlobAsync();
			if (!logNode.Complete)
			{
				logger.LogWarning("Log {LogId} is still active; the download only includes data persisted to storage", Id);
			}

			DirectoryReference.CreateDirectory(Output.Directory);
			await using FileStream outputStream = FileReference.Open(Output, FileMode.Create, FileAccess.Write);
			foreach (LogChunkRef chunkRef in logNode.TextChunkRefs)
			{
				LogChunkNode chunk = await chunkRef.Target.ReadBlobAsync();
				ReadOnlyMemory<byte> data = (Format == LogDownloadFormat.Text && logNode.Format == LogFormat.Json)
					? chunk.ConvertJsonToPlainText(logger).Data
					: chunk.Data;
				await outputStream.WriteAsync(data);
			}

			logger.LogInformation("Downloaded log {LogId} ({LineCount:n0} lines, {Length:n0} bytes) to {Output}", Id, logNode.LineCount, outputStream.Length, Output);
			return 0;
		}
	}
}
