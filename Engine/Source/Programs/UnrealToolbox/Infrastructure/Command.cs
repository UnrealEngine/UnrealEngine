// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;

namespace UnrealToolbox
{
	[JsonConverter(typeof(JsonStringEnumConverter))]
	enum CommandType
	{
		OpenUrl,
	}

	class Command
	{
		public CommandType Type { get; set; }
		public string? Argument { get; set; }
	}

	class CommandList
	{
		public List<Command> Commands { get; set; } = new List<Command>();
	}

	class CommandHelper
	{
		internal const string MutexName = "UnrealToolbox-CommandMutex";

		static FileReference CommandFile => FileReference.Combine(Program.DataDir, "Commands.json");

		static readonly JsonSerializerOptions s_jsonOptions = new JsonSerializerOptions
		{
			AllowTrailingCommas = true,
			DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
			PropertyNameCaseInsensitive = true,
			PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
			WriteIndented = true
		};

		public static void Enqueue(Command command)
		{
			Enqueue(command, CommandFile, MutexName);
		}

		internal static void Enqueue(Command command, FileReference commandFile, string mutexName)
		{
			RunUnderMutex(mutexName, () =>
			{
				CommandList commandList = ReadCommandList(commandFile);
				commandList.Commands.Add(command);
				WriteCommandList(commandFile, commandList);
			});
		}

		public static List<Command> DequeueAll()
		{
			return DequeueAll(CommandFile, MutexName);
		}

		internal static List<Command> DequeueAll(FileReference commandFile, string mutexName)
		{
			CommandList? commandList = null;
			RunUnderMutex(mutexName, () =>
			{
				commandList = ReadCommandList(commandFile);
				FileReference.Delete(commandFile);
			});
			return commandList?.Commands ?? new List<Command>();
		}

		static void RunUnderMutex(string name, Action action)
		{
			using Mutex mutex = SingleInstanceMutex.OpenUserMutex(name);
			try
			{
				mutex.WaitOne();
			}
			catch (AbandonedMutexException)
			{
				// Ignore
			}

			try
			{
				action();
			}
			finally
			{
				mutex.ReleaseMutex();
			}
		}

		static CommandList ReadCommandList(FileReference commandFile)
		{
			CommandList? commandList = null;
			using (FileStream? stream = FileTransaction.OpenRead(commandFile))
			{
				if (stream == null)
				{
					commandList = new CommandList();
				}
				else
				{
					try
					{
						commandList = JsonSerializer.Deserialize<CommandList>(stream, s_jsonOptions) ?? new CommandList();
					}
					catch
					{
						commandList = new CommandList();
					}
				}
			}
			return commandList;
		}

		static void WriteCommandList(FileReference commandFile, CommandList commandList)
		{
			using (FileTransactionStream? stream = FileTransaction.OpenWrite(commandFile))
			{
				JsonSerializer.Serialize(stream, commandList, s_jsonOptions);
				stream.CompleteTransaction();
			}
		}
	}
}
