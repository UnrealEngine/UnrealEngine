// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	/// <summary>
	/// A marketplace failure with a message explicitly safe to show to the user.
	/// Do not include raw server responses, process output, credentials or paths.
	/// </summary>
	sealed class ToolMarketplaceException : Exception
	{
		public ToolMarketplaceException(string message) : base(message)
		{
		}
	}
}
