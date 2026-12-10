// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ASDToolShaderUtils.h"

#include "Serialization/LargeMemoryReader.h"
#include "ShaderCompilerCore.h"
#include "ShaderCodeArchive.h"

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Decompress a shader archive entry into its component parts.
//--------------------------------------------------------------------------------------------------
void DecompressAndExtract(
	const FShaderCodeEntry& Entry,
	const uint8* CompressedPtr,
	TArray<uint8>& UncompressedBuffer,
	TArrayView64<const uint8>& OutShaderCode,
	TArrayView64<const uint8>& OutSRTData)
{
	UncompressedBuffer.SetNumUninitialized(Entry.GetUncompressedSize());

	if (Entry.GetUncompressedSize() != Entry.Size)
	{
		ShaderCodeArchive::DecompressShaderWithOodle(
			UncompressedBuffer.GetData(), Entry.GetUncompressedSize(),
			CompressedPtr, Entry.Size);
	}
	else
	{
		FMemory::Memcpy(UncompressedBuffer.GetData(), CompressedPtr, Entry.GetUncompressedSize());
	}

	// Parse past the SRT to get to the shader code
	FLargeMemoryReader ShaderReader(UncompressedBuffer.GetData(), UncompressedBuffer.Num());
	FShaderResourceTable SRT;
	ShaderReader << SRT;

	const uint32 ShaderCodeStart = (uint32)ShaderReader.Tell();
	if (!ensureMsgf(ShaderCodeStart <= Entry.GetUncompressedSize(),
		TEXT("DecompressAndExtract: SRT extends past uncompressed buffer -- malformed archive entry, skipping")))
	{
		return; // OutShaderCode/OutSRTData left as empty default-initialized views
	}
	uint32 ShaderCodeSize = Entry.GetUncompressedSize() - ShaderCodeStart;

	// Strip the optional-data trailer that UE appends after the DXBC container.
	uint32 OptionalDataSize = 0;
	if (ShaderCodeSize > sizeof(uint32))
	{
		const uint8* End = UncompressedBuffer.GetData() + UncompressedBuffer.Num();
		OptionalDataSize = ((const unaligned_uint32*)End)[-1];
		OptionalDataSize = FMath::Min(OptionalDataSize, ShaderCodeSize);
		ShaderCodeSize -= OptionalDataSize;
	}

	OutSRTData    = TArrayView64<const uint8>(UncompressedBuffer.GetData(), ShaderCodeStart);
	OutShaderCode = TArrayView64<const uint8>(UncompressedBuffer.GetData() + ShaderCodeStart, ShaderCodeSize);
}

} // namespace ASDTool
