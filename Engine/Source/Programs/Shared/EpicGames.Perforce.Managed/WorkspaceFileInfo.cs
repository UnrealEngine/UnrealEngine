// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using System.Text;
using EpicGames.Core;

namespace EpicGames.Perforce.Managed
{
	/// <summary>
	/// Stores information about a file that has been staged into a workspace
	/// </summary>
	class WorkspaceFileInfo
	{
		public readonly WorkspaceDirectoryInfo Directory;
		public readonly Utf8String Name;
		public long Length;
		public long LastModifiedTicks;
		public bool ReadOnly;
		public readonly FileContentId ContentId;

		public WorkspaceFileInfo(WorkspaceDirectoryInfo directory, Utf8String name, FileContentId contentId)
		{
			Directory = directory;
			Name = name;
			ContentId = contentId;
		}

		public WorkspaceFileInfo(WorkspaceDirectoryInfo directory, Utf8String name, FileInfo info, FileContentId contentId)
			: this(directory, name, info.Length, info.LastWriteTimeUtc.Ticks, info.Attributes.HasFlag(FileAttributes.ReadOnly), contentId)
		{
		}

		public WorkspaceFileInfo(WorkspaceDirectoryInfo directory, Utf8String name, long length, long lastModifiedTicks, bool readOnly, FileContentId contentId)
		{
			Directory = directory;
			Name = name;
			Length = length;
			LastModifiedTicks = lastModifiedTicks;
			ReadOnly = readOnly;
			ContentId = contentId;
		}

		public void SetMetadata(long length, long lastModifiedTicks, bool readOnly)
		{
			Length = length;
			LastModifiedTicks = lastModifiedTicks;
			ReadOnly = readOnly;
		}

		public void UpdateMetadata()
		{
			FileInfo info = new(GetFullName());
			if (info.Exists)
			{
				Length = info.Length;
				LastModifiedTicks = info.LastWriteTimeUtc.Ticks;
				ReadOnly = info.Attributes.HasFlag(FileAttributes.ReadOnly);
			}
		}

		public bool MatchesAttributes(FileInfo info)
		{
			return Length == info.Length && LastModifiedTicks == info.LastWriteTimeUtc.Ticks && (info.Attributes.HasFlag(FileAttributes.ReadOnly) == ReadOnly);
		}

		public string GetClientPath()
		{
			StringBuilder builder = new();
			Directory.AppendClientPath(builder);
			builder.Append(Name);
			return builder.ToString();
		}

		public string GetFullName()
		{
			StringBuilder builder = new();
			Directory.AppendFullPath(builder);
			builder.Append(Path.DirectorySeparatorChar);
			builder.Append(Name);
			return builder.ToString();
		}

		public FileReference GetLocation()
		{
			return new FileReference(GetFullName());
		}

		public override string ToString()
		{
			return GetFullName();
		}
	}

	static class WorkspaceFileInfoExtensions
	{
		public static WorkspaceFileInfo ReadWorkspaceFileInfo(this MemoryReader reader, WorkspaceDirectoryInfo directory)
		{
			Utf8String name = reader.ReadNullTerminatedUtf8String();
			long length = reader.ReadInt64();
			long lastModifiedTicks = reader.ReadInt64();
			bool readOnly = reader.ReadBoolean();
			FileContentId contentId = reader.ReadFileContentId();
			return new WorkspaceFileInfo(directory, name, length, lastModifiedTicks, readOnly, contentId);
		}

		public static void WriteWorkspaceFileInfo(this MemoryWriter writer, WorkspaceFileInfo fileInfo)
		{
			writer.WriteNullTerminatedUtf8String(fileInfo.Name);
			writer.WriteInt64(fileInfo.Length);
			writer.WriteInt64(fileInfo.LastModifiedTicks);
			writer.WriteBoolean(fileInfo.ReadOnly);
			writer.WriteFileContentId(fileInfo.ContentId);
		}

		public static int GetSerializedSize(this WorkspaceFileInfo fileInfo)
		{
			return fileInfo.Name.GetNullTerminatedSize() + sizeof(long) + sizeof(long) + sizeof(byte) + fileInfo.ContentId.GetSerializedSize();
		}
	}
}
