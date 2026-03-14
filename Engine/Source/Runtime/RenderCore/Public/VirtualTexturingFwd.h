// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class IAllocatedVirtualTexture;
class IAdaptiveVirtualTexture;
struct FAllocatedVTDescription;
struct FAdaptiveVTDescription;
union FVirtualTextureProducerHandle;
struct FVTProducerDescription;
class IVirtualTexture;
struct FVTProducerDescription;

typedef void (FVTProducerDestroyedFunction)(const FVirtualTextureProducerHandle& InHandle, void* Baton);
