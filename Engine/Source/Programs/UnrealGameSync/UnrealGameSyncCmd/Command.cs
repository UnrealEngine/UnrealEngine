// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Threading.Tasks;
using UnrealGameSync;

namespace UnrealGameSyncCmd
{
	internal interface ICommand
	{

	}

	internal abstract class Command : ICommand
	{
		internal static BuildConfig EditorConfig => BuildConfig.Development;

		public abstract Task ExecuteAsync(CommandContext context);

		/// <summary>
		/// Whether the command stops cleanly when its context's cancellation token is cancelled: Ctrl+C then cancels it rather than ending the process
		/// </summary>
		public virtual bool HandlesCancellation => false;
	}
}
