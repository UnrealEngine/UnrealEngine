// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Projects;
using EpicGames.Horde.Users;

namespace EpicGames.Horde.BuildHealth
{
	/// <summary>
	/// Describes a build health filter.
	/// </summary>
	public interface IBuildHealthFilter
	{
		/// <summary>
		/// The id of the filter.
		/// </summary>
		BuildHealthFilterId Id { get; }

		/// <summary>
		/// Owner of the filter.
		/// </summary>
		UserId? Owner { get; }

		/// <summary>
		/// The underyling query of the filter.
		/// </summary>
		string FilterQuery { get; }

		/// <summary>
		/// The name of the filter.
		/// </summary>
		string FilterName { get; }

		/// <summary>
		/// A description of the filter.
		/// </summary>
		string? FilterDescription { get; }

		/// <summary>
		/// The project the filter belongs to.
		/// </summary>
		ProjectId FilterProject { get; }

		/// <summary>
		/// Whether this filter is personal (visible to, and editable by, only its owner).
		/// When false, the filter is shared/global and visible to anyone who can view the project.
		/// Filters created before this property existed are treated as shared (false).
		/// </summary>
		bool IsPersonalFilter { get; }

		/// <summary>
		/// The last time this filter was updated (UTC).
		/// </summary>
		DateTime UpdateTimeUtc { get; }
	}
}
