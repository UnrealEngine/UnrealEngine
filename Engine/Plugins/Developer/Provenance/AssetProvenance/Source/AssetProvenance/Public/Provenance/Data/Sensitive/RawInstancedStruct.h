// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"

namespace UE::AssetProvenance
{
/** Custom data exactly as it is hashed. Parsed only after its hash has been checked. */
struct FRawInstancedStruct
{
	/** The struct's text (UScriptStruct::ExportText, naming the struct type), UTF-8. */
	TArray<uint8> Payload;
};
}
