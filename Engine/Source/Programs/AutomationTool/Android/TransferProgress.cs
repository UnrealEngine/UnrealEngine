// Copyright Epic Games, Inc. All Rights Reserved.
// Shared between UnrealAndroidFileToolSA and UnrealIOSFileToolSA.

namespace AutomationTool
{
	/// <summary>
	/// Progress snapshot for a single file transfer, reported via IProgress&lt;T&gt;.
	/// </summary>
	public record TransferProgress(
		string FileName,
		long   BytesDone,
		long   TotalBytes,
		long   BytesPerSec,
		int    FileIndex,
		int    FileCount
	);
}
