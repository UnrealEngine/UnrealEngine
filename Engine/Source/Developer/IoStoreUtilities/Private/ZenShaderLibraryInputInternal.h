// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Memory/MemoryFwd.h"
#include "Templates/UniquePtrFwd.h"

class FCbObject;
class IShaderLibraryInput;
struct FZenShaderLibraryOutput;
namespace UE { class FZenStoreHttpClient; }

/** Decode the identity and Stage views without constructing cooker-only reusable/consumed state. */
bool LoadZenShaderLibraryStageMetadata(FMemoryView RawBytes, FZenShaderLibraryOutput& OutOutput, FString& OutError);

/** Reuse the owning inventory returned by an existing FCookedPackageStore load; never fetch it a second time. */
bool PrepareZenShaderLibraryInputs(FCbObject&& LoadedOplog,
	UE::FZenStoreHttpClient& Client, TMap<FString, TUniquePtr<IShaderLibraryInput>>& OutInputs, FString& OutError);
