// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class IShaderFormat;

namespace UE::DerivedData { class IBuildFunctionFactory; }

namespace UE::ShaderBuild
{

/** A format and one version of it for which to register a build function. */
struct FShaderBuildFunctionFormat
{
	FName Format;
	uint32 FormatVersion = 0;
};

/**
 * Registers the shader and pipeline build functions of every format of one shader format module.
 *
 * Declare it as a member of the module and call Register from StartupModule.
 */
class FShaderBuildFunctions
{
public:
	SHADERBUILD_API FShaderBuildFunctions();
	SHADERBUILD_API ~FShaderBuildFunctions();

	FShaderBuildFunctions(const FShaderBuildFunctions&) = delete;
	FShaderBuildFunctions& operator=(const FShaderBuildFunctions&) = delete;

	SHADERBUILD_API void Register(TNotNull<const IShaderFormat*> ShaderFormat, const FGuid& ModuleVersion);
	SHADERBUILD_API void Register(TNotNull<const IShaderFormat*> ShaderFormat, const FGuid& ModuleVersion, TConstArrayView<FShaderBuildFunctionFormat> Formats);
	SHADERBUILD_API void Unregister();

private:
	TArray<TUniquePtr<DerivedData::IBuildFunctionFactory>> Factories;
};

} // UE::ShaderBuild
