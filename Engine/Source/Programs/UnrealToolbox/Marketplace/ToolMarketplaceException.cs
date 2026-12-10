// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	/// <summary>
	/// A marketplace failure with a message explicitly safe to show to the user.
	/// Do not include raw server responses, process output, credentials or paths.
	/// </summary>
	sealed class ToolMarketplaceException : Exception
	{
		public ToolId? ToolId { get; }

		public ToolMarketplaceException(string message, ToolId? toolId = null, Exception? innerException = null) : base(message, innerException)
		{
			ToolId = toolId;
		}
	}

	/// <summary>
	/// A download that did not match the hash its source published, such as a GitHub asset digest or a Horde content tree.
	/// The message is shown to users unchanged. Keep diagnostics in the log or the inner exception.
	/// </summary>
	sealed class DownloadVerificationException : Exception
	{
		public DownloadVerificationException(string message, Exception? innerException = null) : base(message, innerException)
		{
		}
	}
}
