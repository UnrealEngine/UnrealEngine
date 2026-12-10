// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.IoStore
{
	/// <summary>
	/// A C# representation of the bulkdata flags enum EBulkDataFlags which is declared in
	/// Engine\Source\Runtime\CoreUObject\Public\Serialization\BulkData.h
	/// </summary>
	[Flags]
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "CA1028:Enum Storage should be Int32", Justification = "Interop: Match the original cpp enum")]
	public enum BulkDataFlags : uint
	{
		/// <summary>No flags are set</summary>
		None							= 0,

		/// <summary>The payload was stored at the end of the package file rather than inline when the package was saved/cooked.</summary>
		PayloadAtEndOfFile				= 1u << 0,

		/// <summary>The payload should be (de)compressed using ZLIB during serialization.</summary>
		SerializeCompressedZLIB			= 1u << 1,

		/// <summary>Force usage of element-by-element serialization over bulk serialization.</summary>
		ForceSingleElementSerialization = 1u << 2,

		/// <summary>The payload is unloaded from memory after it has been accessed via Lock/Unlock.</summary>
		SingleUse						= 1u << 3,

		/// <summary>Set before saving/cooking to force the payload to be stored inline.</summary>
		ForceInlinePayload				= 1u << 6,

		/// <summary>The payload is stored in its own file (.ubulk, .uptnl or .m.ubulk depending on other flags).</summary>
		PayloadInSeparateFile			= 1u << 8,

		/// <summary>Set before cooking to force the payload to be stored at the end of the package file rather than inline.</summary>
		ForceNOTInlinePayload			= 1u << 10,

		/// <summary>The payload is optional at runtime and should be stored in a .uptnl file (ignored if the payload is also inline).</summary>
		OptionalPayload					= 1u << 11,

		/// <summary>The payload should support memory mapping at runtime and be stored in a .m.ubulk file (ignored if the payload is also inline).</summary>
		MemoryMappedPayload				= 1u << 12,

		/// <summary>The size and offset values were serialized as 64-bit types rather than the default 32-bit.</summary>
		Size64Bit						= 1u << 13,

		/// <summary>The non-optional payload is stored as duplicate data in both the .ubulk and .uptnl files (ignored if the payload is also inline).</summary>
		DuplicateNonOptionalPayload		= 1u << 14,

		/// <summary>The serialized payload offset is already correct and does not need adjusting via an additional linker offset (older legacy behavior).</summary>
		NoOffsetFixUp					= 1u << 16,

		/// <summary>The payload is stored in the workspace domain version of the file. Set internally only.</summary>
		WorkspaceDomainPayload			= 1u << 17,

		/// <summary>The bulk data can be loaded from its file at any time. Set internally only.</summary>
		LazyLoadable					= 1u << 18,

		/// <summary>Assigned at runtime to indicate the bulk data should be considered for discard even if it cannot be reloaded from disk.</summary>
		AlwaysAllowDiscard				= 1u << 28,

		/// <summary>Assigned at runtime to indicate the bulk data allocation is a memory mapped region of a file rather than raw data.</summary>
		DataIsMemoryMapped				= 1u << 30,

		/// <summary>Assigned at runtime to indicate the bulk data should be loaded via the I/O Dispatcher rather than file paths.</summary>
		UsesIoDispatcher				= 1u << 31,
	}
}