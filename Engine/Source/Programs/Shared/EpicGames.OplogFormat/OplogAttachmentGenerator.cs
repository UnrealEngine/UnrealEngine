// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Serialization;
using System.Collections.Generic;

namespace EpicGames.OplogFormat
{
	/// <summary>
	/// Attachment on the OplogEntry of a generator package, listing the packages it generated in the cook. Mirrors
	/// FOplogAttachmentGenerator in Engine/Source/Developer/OplogFormat, which documents the schema; change the two
	/// together.
	/// </summary>
	public sealed class OplogAttachmentGenerator : OplogAttachment
	{
		/// <summary>The attachment's field name in the OplogEntry.</summary>
		public const string Name = "meta.cook.generator";

		/// <summary>The package names of the generated packages.</summary>
		public List<string> GeneratedPackages { get; } = [];

		/// <inheritdoc/>
		public override string GetName() => Name;

		/// <inheritdoc/>
		public override void Save(CbWriter writer)
		{
			OplogFormatUtils.WriteNames(writer, "GeneratedPackages", GeneratedPackages);
		}

		/// <inheritdoc/>
		public override bool TryLoad(CbObject obj)
		{
			return OplogFormatUtils.TryReadNames(obj["GeneratedPackages"], GeneratedPackages);
		}
	}
}
