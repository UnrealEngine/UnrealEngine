// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
