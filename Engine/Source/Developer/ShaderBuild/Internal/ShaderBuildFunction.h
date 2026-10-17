// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/SharedString.h"
#include "CoreTypes.h"
#include "DerivedDataBuildFunction.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#if WITH_EDITORONLY_DATA

class IShaderFormat;

namespace UE::DerivedData { class IBuildFunctionFactory; }

namespace UE::ShaderBuild
{

enum class EShaderBuildFunction : uint8;

/**
 * Base of the Compile<Format>Shader and Compile<Format>ShaderPipeline build functions of one shader format.
 * The schema is in ShaderBuildSchema.h. Format modules register their functions with FShaderBuildFunctions.
 *
 * The version is composed once, at construction, and tracks only the version of one format.
 */
class FShaderBuildFunctionBase : public DerivedData::IBuildFunction
{
public:
	const FUtf8SharedString& GetName() const final
	{
		return Name;
	}

	FGuid GetVersion() const final
	{
		return Version;
	}

	SHADERBUILD_API static FGuid ComposeVersion(const FGuid& KindVersion, const FGuid& ModuleVersion, FName Format, uint32 FormatVersion);

protected:
	SHADERBUILD_API FShaderBuildFunctionBase(const IShaderFormat& ShaderFormat, FName Format, EShaderBuildFunction Kind, const FGuid& ModuleVersion);
	SHADERBUILD_API void ConfigureBuild(DerivedData::FBuildConfigContext& Context) const;

	const IShaderFormat& ShaderFormat;
	const FName Format;

private:
	const FUtf8SharedString Name;
	const FGuid Version;
};

/** Compiles one preprocessed shader. */
class FShaderBuildFunction final : public FShaderBuildFunctionBase
{
public:
	SHADERBUILD_API FShaderBuildFunction(const IShaderFormat& ShaderFormat, FName Format, const FGuid& ModuleVersion);
	SHADERBUILD_API void Configure(DerivedData::FBuildConfigContext& Context) const final;
	SHADERBUILD_API void Build(DerivedData::FBuildContext& Context) const final;
};

/** Compiles the preprocessed stages of a shader pipeline together. */
class FShaderPipelineBuildFunction final : public FShaderBuildFunctionBase
{
public:
	SHADERBUILD_API FShaderPipelineBuildFunction(const IShaderFormat& ShaderFormat, FName Format, const FGuid& ModuleVersion);
	SHADERBUILD_API void Configure(DerivedData::FBuildConfigContext& Context) const final;
	SHADERBUILD_API void Build(DerivedData::FBuildContext& Context) const final;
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
	SHADERBUILD_API void Unregister();

private:
	TArray<TUniquePtr<DerivedData::IBuildFunctionFactory>> Factories;
};

} // UE::ShaderBuild

#endif // WITH_EDITORONLY_DATA
