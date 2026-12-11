// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Serialization;
using System.Collections.Generic;

namespace EpicGames.OplogFormat
{
	/// <summary>
	/// Key listing the generator packages that have an OplogEntry. Mirrors FOplogKeyGenerators in
	/// Engine/Source/Developer/OplogFormat, which documents the schema; change the two together.
	/// </summary>
	public sealed class OplogKeyGenerators : OplogKey
	{
		/// <summary>The value of the OplogEntry's "key" field.</summary>
		public const string Name = "Cook.Generators";

		/// <summary>The package names of the generator packages.</summary>
		public List<string> Generators { get; } = [];

		/// <inheritdoc/>
		public override string GetName() => Name;

		/// <inheritdoc/>
		public override void Save(CbWriter writer)
		{
			OplogFormatUtils.WriteNames(writer, "Generators", Generators);
		}

		/// <inheritdoc/>
		public override bool TryLoad(CbObject obj)
		{
			return OplogFormatUtils.TryReadNames(obj["Generators"], Generators);
		}
	}
}
