// Copyright Epic Games, Inc. All Rights Reserved.

using HordeServer.Utilities;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;

namespace HordeServer.VersionControl.Lore
{
	/// <summary>
	/// Controller for Lore VCS operations
	/// </summary>

	[Authorize]
	[ApiController]
	public class LoreController : HordeControllerBase
	{
	}
}
