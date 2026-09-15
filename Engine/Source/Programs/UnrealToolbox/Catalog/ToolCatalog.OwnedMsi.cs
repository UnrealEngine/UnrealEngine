// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		static bool CanResumeRetainedMsi(ItemState state, ToolDeploymentId? deployment)
			=> CanResumeInstallHandoff(state, deployment);

		bool HasOwnedMsiReceipt(ToolId toolId, MsiLifecycleIntent intent)
			=> intent.ToolboxOperationId is Guid operationId && ToolboxMsiGate.HasCleanReceipt(toolId.ToString(), operationId, _ownedMsiStateDirectory);
	}
}
