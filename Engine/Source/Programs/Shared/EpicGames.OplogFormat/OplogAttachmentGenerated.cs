// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Serialization;
using System.Collections.Generic;

namespace EpicGames.OplogFormat
{
	/// <summary>
	/// Attachment on the OplogEntry of a generated package, holding the data about the package that an incremental cook
	/// needs to decide whether the package has to be cooked again. Mirrors FOplogAttachmentGenerated in
	/// Engine/Source/Developer/OplogFormat, which documents the schema; change the two together.
	/// </summary>
	public sealed class OplogAttachmentGenerated : OplogAttachment
	{
		/// <summary>The attachment's field name in the OplogEntry.</summary>
		public const string Name = "meta.cook.generated";

		/// <summary>Hash of the inputs the generated package was created from.</summary>
		public IoHash PackageSavedHash { get; set; }

		/// <summary>The path names of the classes of the objects in the package.</summary>
		public List<string> ImportedClasses { get; } = [];

		/// <summary>Whether the package was created as a map rather than as an asset.</summary>
		public bool IsMap { get; set; }

		/// <inheritdoc/>
		public override string GetName() => Name;

		/// <inheritdoc/>
		public override void Save(CbWriter writer)
		{
			writer.WriteHash("PackageSavedHash", PackageSavedHash);
			OplogFormatUtils.WriteNames(writer, "ImportedClasses", ImportedClasses);
			writer.WriteBool("IsMap", IsMap);
		}

		/// <inheritdoc/>
		public override bool TryLoad(CbObject obj)
		{
			CbField packageSavedHashField = obj["PackageSavedHash"];
			CbField isMapField = obj["IsMap"];
			PackageSavedHash = packageSavedHashField.AsHash();
			IsMap = isMapField.AsBool();
			bool ok = packageSavedHashField.IsHash();
			ok &= OplogFormatUtils.TryReadNames(obj["ImportedClasses"], ImportedClasses);
			ok &= isMapField.IsBool();
			return ok;
		}
	}
}
