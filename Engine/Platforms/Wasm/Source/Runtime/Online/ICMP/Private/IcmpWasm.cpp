// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.1): network byte order for UDPPing.cpp (WebAssembly is little-endian).

#include "CoreMinimal.h"

uint16 NtoHS(uint16 Value) { return ByteSwap(Value); }
uint16 HtoNS(uint16 Value) { return ByteSwap(Value); }
uint32 NtoHL(uint32 Value) { return ByteSwap(Value); }
uint32 HtoNL(uint32 Value) { return ByteSwap(Value); }
