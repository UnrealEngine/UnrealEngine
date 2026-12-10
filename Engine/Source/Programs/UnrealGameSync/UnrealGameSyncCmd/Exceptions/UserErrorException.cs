// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealGameSyncCmd.Exceptions
{
	public sealed class UserErrorException : Exception
	{
		public LogEvent Event { get; }
		public int Code { get; }

		public UserErrorException(LogEvent evt)
			: base(evt.ToString())
		{
			Event = evt;
			Code = 1;
		}

		public UserErrorException(string message, params object[] args)
			: this(LogEvent.Create(LogLevel.Error, message, args))
		{
		}

		/// <summary>
		/// With an exit code other than 1 (see <see cref="UnrealGameSync.UgsExitCodes"/>)
		/// </summary>
		public UserErrorException(int code, string message, params object[] args)
			: base(LogEvent.Create(LogLevel.Error, message, args).ToString())
		{
			Event = LogEvent.Create(LogLevel.Error, message, args);
			Code = code;
		}
	}
}
