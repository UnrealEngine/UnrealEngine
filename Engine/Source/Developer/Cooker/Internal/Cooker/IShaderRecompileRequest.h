// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

class FArchive;

namespace UE::Cook
{

/** A cook-on-the-fly client's request to recompile shaders. The host reads it and compiles it; the server only schedules it. */
class IShaderRecompileRequest
{
public:
	virtual ~IShaderRecompileRequest() = default;

	/** Game thread only. */
	virtual void Recompile(const FString& OutputDirectory) = 0;
	/** Writes what Recompile produced, in the format the client reads. */
	virtual void WriteResult(FArchive& Ar) = 0;
};

} // namespace UE::Cook
