// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Templates/UniquePtr.h"

class IShaderFormat;

namespace UE::DerivedData { class IBuildFunctionFactory; }

namespace UE::ShaderBuild
{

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
	SHADERBUILD_API void Unregister();

private:
	TArray<TUniquePtr<DerivedData::IBuildFunctionFactory>> Factories;
};

} // UE::ShaderBuild
