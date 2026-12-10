// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextureBuildOutput.h"

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/Utf8String.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Templates/Function.h"
#include "TextureBuildUtilities.h"

namespace UE::TextureBuildUtilities
{

void VisitTextureBuildOutputValues(
	const FTextureBuildOutput& Output,
	TFunctionRef<void (FUtf8StringView Name, const FCompositeBuffer& Data)> Visitor)
{
	for (int32 MipIndex = 0; MipIndex < Output.NumStreamingMips; MipIndex++)
	{
		TUtf8StringBuilder<10> StreamingMipName;
		StreamingMipName << "Mip" << MipIndex;
		Visitor(StreamingMipName.ToView(), FCompositeBuffer(Output.MipBuffers[MipIndex]));
	}

	//
	// The actual streaming mips for the build might be different based on packed mip tails... however in order
	// to facilitate input/output connection between build jobs we want to always emit the full set of streaming mips
	// as outputs even if they are empty.
	//
	if (Output.TextureExtendedData.NumMipsInTail)
	{
		int32 UnadjustedNumStreamingMips = Output.TextureDescription.GetNumStreamingMips(nullptr, Output.EngineParameters);
		if (UnadjustedNumStreamingMips != Output.NumStreamingMips)
		{
			const FCompositeBuffer EmptyBuffer(FUniqueBuffer::Alloc(0).MoveToShared());
			for (int32 EmptyStreamingMipIndex = Output.NumStreamingMips; EmptyStreamingMipIndex < UnadjustedNumStreamingMips; EmptyStreamingMipIndex++)
			{
				TUtf8StringBuilder<10> StreamingMipName;
				StreamingMipName << "Mip" << EmptyStreamingMipIndex;
				Visitor(StreamingMipName.ToView(), EmptyBuffer);
			}
		}
	}

	if (Output.NumStreamingMips != Output.NumEncodedMips)
	{
		// we need to pass the non streaming mips all packed together, and we can't append composite buffers (?)
		TArray<FSharedBuffer> NonStreamingMips;
		NonStreamingMips.Reserve(Output.NumEncodedMips - Output.NumStreamingMips);
		for (int32 MipIndex = Output.NumStreamingMips; MipIndex < Output.NumEncodedMips; MipIndex++)
		{
			NonStreamingMips.Add(Output.MipBuffers[MipIndex]);
		}
		Visitor(UTF8TEXTVIEW("MipTail"), FCompositeBuffer(MoveTemp(NonStreamingMips)));
	}

	Visitor(UTF8TEXTVIEW("EncodedTextureDescription"), EncodedTextureDescription::ToCompactBinary(Output.TextureDescription).GetBuffer());
	Visitor(UTF8TEXTVIEW("EncodedTextureExtendedData"), EncodedTextureExtendedData::ToCompactBinary(Output.TextureExtendedData).GetBuffer());

	Visitor(UTF8TEXTVIEW("CPUCopyImageInfo"), Output.CPUCopyImageInfo);
	Visitor(UTF8TEXTVIEW("CPUCopyRawData"), FCompositeBuffer(Output.CPUCopyRawData));
}

} // UE::TextureBuildUtilities
