// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	static class ToolboxTelemetrySession
	{
		public static string CreateSessionId()
		{
			return Guid.NewGuid().ToString("N");
		}
	}
}
