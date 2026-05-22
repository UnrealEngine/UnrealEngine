// Copyright Epic Games, Inc. All Rights Reserved.
// Shared between UnrealAndroidFileToolSA, UnrealIOSFileToolSA, UnrealMobileFileToolSA.
// Linked via <Compile Include> in each SA csproj.
#nullable enable

namespace AutomationTool
{
	/// <summary>Category of a server-reported (or client-detected) failure. Maps common patterns
	/// to actionable buckets so callers can branch (e.g. retry vs alert vs abort).</summary>
	public enum ServerErrorCategory
	{
		Other,
		StorageFull,        // ENOSPC / "no space left on device" / "disk full"
		AccessDenied,       // EACCES / "permission denied" / "access denied"
		PathNotFound,       // ENOENT / "file not found" / "not a directory"
		InvalidArgument,    // EINVAL / "invalid mtime" / "invalid path"
		IOError,            // generic I/O failure
		Cancelled,          // CancellationToken-driven abort (client side, not server)
		ConnectionLost,     // socket dropped mid-operation
		NotSupported,       // operation unsupported by this server version
	}

	/// <summary>Structured server-error captured by AndroidFileClient / IOSTcpFileClient /
	/// IOSFileClient. Callers may read it via &lt;Client&gt;.LastError after an operation returns
	/// false, to surface specific reasons (e.g. wrap into an AutomationException with the
	/// Suggestion in the build log).</summary>
	public sealed record ServerError(
		ServerErrorCategory Category,
		string Operation,            // e.g. "FileRead", "PushFile", "DirList"
		string Message,              // friendly summary
		string Suggestion,           // actionable hint for the operator
		string? RawServerMessage     // raw v102+ string from the server, if any
	);
}
