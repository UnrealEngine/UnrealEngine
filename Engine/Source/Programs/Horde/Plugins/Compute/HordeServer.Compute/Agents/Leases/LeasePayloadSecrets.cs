// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Google.Protobuf;
using Google.Protobuf.WellKnownTypes;
using HordeCommon.Rpc.Messages;
using HordeCommon.Rpc.Tasks;

namespace HordeServer.Agents.Leases
{
	/// <summary>
	/// Removes secret material (bearer tokens, compute keys, workspace credentials) from the task payload of a lease.
	/// The payload stays a valid <see cref="Any"/> with the same type URL and all non-secret fields, so readers which
	/// only look at the task type or its ids keep working after the lease has completed.
	/// </summary>
	public static class LeasePayloadSecrets
	{
		/// <summary>
		/// Returns a copy of the payload with secrets removed.
		/// </summary>
		/// <param name="payload">Serialized <see cref="Any"/> stored on the lease</param>
		/// <returns>The new serialized payload, or null if the payload holds no secrets (or is not a recognized <see cref="Any"/>) and should be left as it is</returns>
		public static byte[]? Clear(ReadOnlyMemory<byte> payload)
		{
			if (payload.Length == 0)
			{
				return null;
			}

			Any any;
			try
			{
				any = Any.Parser.ParseFrom(payload.Span);
			}
			catch (InvalidProtocolBufferException)
			{
				return null;
			}

			IMessage? message;
			bool changed;
			try
			{
				if (any.Is(ExecuteJobTask.Descriptor))
				{
					ExecuteJobTask task = any.Unpack<ExecuteJobTask>();
					changed = ClearJobTask(task);
					message = task;
				}
				else if (any.Is(ComputeTask.Descriptor))
				{
					ComputeTask task = any.Unpack<ComputeTask>();
					changed = ClearComputeTask(task);
					message = task;
				}
				else if (any.Is(ConformTask.Descriptor))
				{
					ConformTask task = any.Unpack<ConformTask>();
					changed = false;
					foreach (RpcAgentWorkspace workspace in task.Workspaces)
					{
						changed |= ClearWorkspace(workspace);
					}
					message = task;
				}
				else
				{
					return null;
				}
			}
			catch (InvalidProtocolBufferException)
			{
				return null;
			}

			if (!changed)
			{
				return null;
			}

			// Keep the original type URL rather than re-packing, so the payload still matches what was written at creation
			return new Any { TypeUrl = any.TypeUrl, Value = message.ToByteString() }.ToByteArray();
		}

		static bool ClearJobTask(ExecuteJobTask task)
		{
			bool changed = false;
			if (task.Token.Length > 0)
			{
				task.Token = String.Empty;
				changed = true;
			}
			changed |= ClearWorkspace(task.Workspace);
			changed |= ClearWorkspace(task.AutoSdkWorkspace);
			return changed;
		}

		static bool ClearComputeTask(ComputeTask task)
		{
			bool changed = false;
			if (!task.Nonce.IsEmpty)
			{
				task.Nonce = ByteString.Empty;
				changed = true;
			}
			if (!task.Key.IsEmpty)
			{
				task.Key = ByteString.Empty;
				changed = true;
			}
			if (!task.Certificate.IsEmpty)
			{
				task.Certificate = ByteString.Empty;
				changed = true;
			}
			return changed;
		}

		static bool ClearWorkspace(RpcAgentWorkspace? workspace)
		{
			bool changed = false;
			if (workspace != null)
			{
				if (workspace.Password != null)
				{
					workspace.Password = null;
					changed = true;
				}
				if (workspace.Ticket != null)
				{
					workspace.Ticket = null;
					changed = true;
				}
			}
			return changed;
		}
	}
}
