// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AES.h"


/**
 * Package-level AES-CTR: file formats
 *
 * An encryption unit is one buffer encrypted in a single call. A counter block is the 16 bytes AES encrypts to produce keystream:
 * The 12 byte IV followed by a 4 byte count of 16 byte AES blocks from the start of the unit. One IV covers 64 GB.
 *
 *
 * '.utoc'
 *
 * FIoStoreTocHeader is 144 bytes and carries:
 *
 *     EncryptionMethod       u8     None | AES (ECB) | AES_CTR
 *     EncryptionIVCount      u32
 *     ChunkIdsSize           u32    (EIoStoreTocVersion::EncryptedTocSections)
 *     ChunkMetaDataSize      u32    (EIoStoreTocVersion::EncryptedTocSections)
 *     SourceHashesSize       u32    (EIoStoreTocVersion::EncryptedTocSections)
 *
 * Body layout:
 *
 *     ... | CompressionBlocks | IV section | DirectoryIndex | ...
 *
 * The IV section is 12 bytes per IV. For AES_CTR: one per compression block, plus one for the directory index, stored last.
 * Zero and absent for ciphers that don't require an IV. Gated on EIoStoreTocVersion::ContainerEncryptionMethod.
 *
 * From EIoStoreTocVersion::EncryptedTocSections the TOC sections that identify content are encrypted too, in two units:
 *
 *     Header | ChunkIds | ... | CompressionBlocks | Block IVs | TOC section IVs | ... | Signatures | PatchFlags | DirectoryIndex | ToolingBlock
 *
 *     RuntimeBlock   ChunkIds, then DirectoryIndex             IV = TOC section IV 0, read at mount
 *     ToolingBlock   ChunkMetas, then SourceHashes             IV = TOC section IV 1, tooling only
 *
 * The block IV section then holds one IV per compression block only. For AES_CTR it's followed by the TOC section IVs,
 * FIoStoreTocHeader::EncryptedTocSectionIVCount of them. Each part is padded to the AES block size, its on-disk size is
 * stored in the header (DirectoryIndexSize for the directory index), so a part can be decrypted on its own by starting the
 * count at its block offset. Unencrypted containers use the same order, unpadded.
 *
 * Signed containers of this version also store an IV signature after the TOC and block signatures, over every IV
 * (block IVs, then TOC section IVs).
 *
 *
 * '.pak'
 *
 * FPakInfo, the record at the end of the file that readers seek to first, carries from FPakInfo::PakFile_Version_EncryptionMethod:
 *
 *     EncryptionMethod       u8
 *     IndexIV                12B
 *     PathHashIndexIV        12B
 *     FullDirectoryIndexIV   12B
 *
 * One IV each for the pak's three separately encrypted index blocks.
 *
 * Per-file IVs live in the index; FPakEntry is unchanged on disk. The index holds file records two ways:
 *   - EncodedPakEntries, a compact bitfield form holding most files. An encrypted file's 12 byte IV sits after its uncompressed size.
 *   - Files, complete FPakEntry structs, for files whose values do not fit the compact form. Their IVs follow as one parallel array.
 *
 *
 * IV derivation
 *
 * Same for both formats and every kind of unit:
 *
 *     IV = first 12 bytes of BLAKE3(DomainSeparator || EncryptionKey (32 bytes) || the bytes about to be encrypted)
 *
 *     DomainSeparator = "UE.IoStoreEncryptionIV.v1\0"
 *
 * The bytes are hashed at their final padded size. The same key and data give the same IV and the same ciphertext, so patch deltas still match.
 * The key is mixed in so an IV cannot be used to confirm a guess at its own plaintext - '.utoc' IVs are stored unencrypted.
 *
 *
 * Unit sizes and seeking
 *
 * '.utoc' encrypts one 64 KB compression block at a time, so every unit starts at count 0 (one IV per unit, counter not used).
 *
 * '.pak' encrypts a whole file's data, or a whole index block, in one call. Reading part of a file starts the count partway in:
 * The byte offset into the unit, divided by 16, is the block number written into the counter block.
 * That is what makes a pak unit randomly accessible without decrypting from its start, and why the offset must be a multiple of 16.
 */

/**
 * I/O chunk encryption method
 */
enum class EIoEncryptionMethod : uint8
{
	None	= 0,
	AES 	= (1 << 0),	// ECB
	AES_CTR	= (1 << 1)
};

CORE_API const TCHAR* LexToString(EIoEncryptionMethod Method, bool* bOutIsKnownMethod=nullptr);
CORE_API bool LexTryParseString(EIoEncryptionMethod& OutMethod, const TCHAR* Buffer);

/** Whether an encryption method needs an IV stored per encrypted buffer. */
constexpr bool EncryptionMethodNeedsStoredIVs(EIoEncryptionMethod Method)
{
	return Method == EIoEncryptionMethod::AES_CTR;
}

/** Whether an encryption method stores no IV per encrypted buffer. */
constexpr bool EncryptionMethodExcludesStoredIVs(EIoEncryptionMethod Method)
{
	return Method == EIoEncryptionMethod::None || Method == EIoEncryptionMethod::AES;
}

/**
 * The initialization vector for one encryption unit, as stored in a container.
 *
 * An encryption unit is whatever was encrypted by a single call, which differs between container formats.
 *
 * '.utoc' encrypts one compression block at a time, and stores one IV per block plus one more for its directory index.
 * '.pak' encrypts an entire entry at a time, and stores one IV per encrypted entry in its index, plus one for each of the three index blocks recorded in its footer.
 */
struct FIoStoreEncryptionIV
{
	static constexpr uint32 SizeInBytes = 12;
	static constexpr uint32 CounterBlockSizeInBytes = 16;

	uint8 Bytes[SizeInBytes] = { 0 };

	/**
	 * Derives an IV from the encryption key and the exact bytes that are about to be encrypted.
	 * Deterministic given the same key and the same plaintext - to support patch size/delta minimization.
	 */
	static CORE_API FIoStoreEncryptionIV FromKeyedContentHash(const FAES::FAESKey& InKey, const void* InData, uint64 InDataSize);

	/** Builds the counter block for the start of a unit: these 12 bytes, then a block number of zero. */
	void ToCounterBlock(uint8(&OutCounterBlock)[CounterBlockSizeInBytes]) const
	{
		ToCounterBlock(OutCounterBlock, 0);
	}

	/**
	 * Builds the counter block as it would look after InStartBlockIndex blocks. Required for pak's.
	 * Supports maximum 64Gb data.
	 */
	void ToCounterBlock(uint8(&OutCounterBlock)[CounterBlockSizeInBytes], uint32 InStartBlockIndex) const
	{
		FMemory::Memcpy(OutCounterBlock, Bytes, SizeInBytes);

		OutCounterBlock[SizeInBytes + 0] = static_cast<uint8>(InStartBlockIndex >> 24);
		OutCounterBlock[SizeInBytes + 1] = static_cast<uint8>(InStartBlockIndex >> 16);
		OutCounterBlock[SizeInBytes + 2] = static_cast<uint8>(InStartBlockIndex >> 8);
		OutCounterBlock[SizeInBytes + 3] = static_cast<uint8>(InStartBlockIndex);
	}
};

static_assert(sizeof(FIoStoreEncryptionIV) == FIoStoreEncryptionIV::SizeInBytes, "Stored IV must be exactly 12 bytes");

/**
 * Cipher selection for one encrypted buffer.
 *
 * Defaults to AES-ECB with no IV, for backwards compatibility. For AES_CTR, IV must point at that buffer's stored IV.
 */
struct FIoBlockCipherParams
{
	EIoEncryptionMethod Method = EIoEncryptionMethod::AES;
	const FIoStoreEncryptionIV* IV = nullptr;
};
