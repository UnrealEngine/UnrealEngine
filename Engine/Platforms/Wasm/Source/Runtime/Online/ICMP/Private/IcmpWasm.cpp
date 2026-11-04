// Copyright Epic Games, Inc. All Rights Reserved.
// Network byte order for UDPPing.cpp (WebAssembly is little-endian).

#include "CoreMinimal.h"

uint16 NtoHS(uint16 Value) { return ByteSwap(Value); }
uint16 HtoNS(uint16 Value) { return ByteSwap(Value); }
uint32 NtoHL(uint32 Value) { return ByteSwap(Value); }
uint32 HtoNL(uint32 Value) { return ByteSwap(Value); }
