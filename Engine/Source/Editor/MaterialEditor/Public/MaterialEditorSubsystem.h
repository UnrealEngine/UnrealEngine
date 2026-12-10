// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Math/Color.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MaterialEditorSubsystem.generated.h"

#define UE_API MATERIALEDITOR_API

class FMaterialShaderMap;
class UAsyncFunctionResultString;
class UMaterialExpression;
class UMaterialInterface;
class UTexture;

namespace UE::MaterialEditor::ShaderQuery
{
	class FCompiles;
}

/** A material quality level, for the shader query functions of UMaterialEditorSubsystem. */
UENUM(meta = (PythonType))
enum class EMaterialEditingQualityLevel : uint8
{
	/**
	 * The shader map the cook builds to serve the editor's material quality level: that level's when the material's
	 * quality switches or overrides use it, otherwise the quality-less one. Results report Default only for the
	 * quality-less shader map.
	 */
	Default,
	Low,
	Medium,
	High,
	Epic
};

UENUM(meta = (PythonType))
enum class EMaterialEvaluationView : uint8
{
	Flat,
	Thumbnail
};

/** One shader a material's shader map holds: what UMaterialEditorSubsystem::ListShaders returns. */
USTRUCT(meta = (PythonType))
struct FMaterialShaderId
{
	GENERATED_BODY()

	/** Shader platform, as its data-driven name, e.g. "PCD3D_SM6" or "VULKAN_SM6". */
	UPROPERTY(meta = (PythonReadOnly))
	FName Platform;

	/** The quality level of the shader map; Default only for the quality-less shader map. */
	UPROPERTY(meta = (PythonReadOnly))
	EMaterialEditingQualityLevel QualityLevel = EMaterialEditingQualityLevel::Default;

	/** Pipeline stage the shader runs in, e.g. "Vertex", "Pixel", "Compute", "Mesh" or "RayHitGroup". */
	UPROPERTY(meta = (PythonReadOnly))
	FName Frequency;

	/** Name of the shader type, e.g. "TBasePassPSFNoLightMapPolicy". */
	UPROPERTY(meta = (PythonReadOnly))
	FName ShaderType;

	/** Name of the vertex factory type, e.g. "FLocalVertexFactory", or "None" for a material shader. */
	UPROPERTY(meta = (PythonReadOnly))
	FName VertexFactory;

	/** Whether this is a mesh material shader, compiled once per vertex factory, rather than a material shader. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsMeshMaterialShader = false;

	/** Permutation of the shader type. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 PermutationId = 0;

	/** Name of the shader pipeline this shader is a stage of, or "None" if it is not a pipeline stage. */
	UPROPERTY(meta = (PythonReadOnly))
	FName Pipeline;
};

/** One compiled shader of a MaterialShaderMapSnapshot: its identity and its statistics. */
USTRUCT(meta = (PythonType))
struct FMaterialShaderRecord : public FMaterialShaderId
{
	GENERATED_BODY()

	/** Instruction count, or 0 when the platform's shader format does not report one. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 Instructions = 0;

	/** Texture samplers the shader uses; the Platform Stats panel's Samplers row is the highest of these. Fully bindless platforms report 0. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 TextureSamplers = 0;

	/** Bound sampler states, or -1 when the platform's shader format does not record bound resource counts. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 Samplers = -1;

	/** Bound shader resource views, or -1 when the platform's shader format does not record bound resource counts. */
	UPROPERTY(meta = (PythonReadOnly, ScriptName = "Srvs"))
	int32 SRVs = -1;

	/** Bound uniform buffers, or -1 when the platform's shader format does not record bound resource counts. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 UniformBuffers = -1;

	/** Bound unordered access views, or -1 when the platform's shader format does not record bound resource counts. */
	UPROPERTY(meta = (PythonReadOnly, ScriptName = "Uavs"))
	int32 UAVs = -1;

	/** Size of the compiled code in bytes. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 CodeBytes = 0;

	/** Whatever else the platform's shader compiler reports for the shader, as text; numeric values convert with float(). */
	UPROPERTY(meta = (PythonReadOnly))
	TMap<FName, FString> PlatformStats;

	/**
	 * Time the compile step took for this shader, wherever it ran: a shader compile worker, a local thread or a
	 * distributed agent. 0 when the compile was not seen from its start, as when the engine attached it to a compile already running.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	float CompileSeconds = 0.0f;

	/** Time preprocessing this shader's source took in the editor process; 0 when the compile was not seen. */
	UPROPERTY(meta = (PythonReadOnly))
	float PreprocessSeconds = 0.0f;
};

/**
 * The code translating a material produces for one platform and quality level, from
 * UMaterialEditorSubsystem::GetMaterialTranslation: the generated material source and the new translator's IR text.
 */
USTRUCT(meta = (PythonType))
struct FMaterialTranslation
{
	GENERATED_BODY()

	/** The material the translation was asked for. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UMaterialInterface> Material;

	/** The material or material instance whose static permutation was translated. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UMaterialInterface> ShaderMapOwner;

	UPROPERTY(meta = (PythonReadOnly))
	FName Platform;

	UPROPERTY(meta = (PythonReadOnly))
	EMaterialEditingQualityLevel QualityLevel = EMaterialEditingQualityLevel::Default;

	/** Whether the new translator (MIR) translated the material. When false the legacy translator did, and Mir is empty. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bUsesNewTranslator = false;

	/** The generated /Engine/Generated/Material.ush, as the Material Editor's HLSL Code tab shows it. */
	UPROPERTY(meta = (PythonReadOnly))
	FString MaterialSource;

	/** The new translator's IR module dump, starting "; Material IR module dump."; empty for the legacy translator. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Mir;
};

/**
 * Parameter values for one evaluation of a material, by parameter name, applied on top of the material's own values.
 * Nothing is created, dirtied or recompiled. Static parameters are not overrides: they choose the shader permutation,
 * so set them on a material instance and evaluate that.
 */
USTRUCT(meta = (PythonType))
struct FMaterialParameterOverrides
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadWrite))
	TMap<FName, float> Scalars;

	UPROPERTY(meta = (PythonReadWrite))
	TMap<FName, FLinearColor> Vectors;

	UPROPERTY(meta = (PythonReadWrite))
	TMap<FName, TObjectPtr<UTexture>> Textures;
};

/**
 * A read-only snapshot of one compile of a material's shader map, from UMaterialEditorSubsystem::CompileShaderMapAsync.
 * Its records are copied when the compile finishes, and it keeps the compiled shader map, so a later edit of
 * the material neither changes nor invalidates it: compile again to see the new state. It refers to the material
 * weakly, so it never keeps an asset from being deleted.
 */
UCLASS(MinimalAPI, meta = (PythonType))
class UMaterialShaderMapSnapshot : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Completes with the record's preprocessed source, every include inlined, as the Material Editor's Shader Code tab
	 * shows it. A pipeline stage may share its source with the standalone shader of the same type.
	 * Raises, and returns None, if Record is not one of this map's records; completes with an error if the map holds no
	 * source for it.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "ShaderQuery")
	UE_API UAsyncFunctionResultString* GetShaderSourceAsync(const FMaterialShaderRecord& Record) const;

	/** The material the compile was asked for; None once it is deleted. */
	UPROPERTY(meta = (PythonReadOnly))
	TWeakObjectPtr<UMaterialInterface> Material;

	/** The material or material instance whose shader map this is; None once it is deleted. */
	UPROPERTY(meta = (PythonReadOnly))
	TWeakObjectPtr<UMaterialInterface> ShaderMapOwner;

	UPROPERTY(meta = (PythonReadOnly))
	FName Platform;

	UPROPERTY(meta = (PythonReadOnly))
	EMaterialEditingQualityLevel QualityLevel = EMaterialEditingQualityLevel::Default;

	/** Errors from the compile. When there are any, Shaders is empty. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> CompileErrors;

	/** Every compiled shader. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FMaterialShaderRecord> Shaders;

	/** Wall-clock time from the start of the compile to its end. */
	UPROPERTY(meta = (PythonReadOnly))
	float CompileSeconds = 0.0f;

	/**
	 * Wall-clock time translating the material for this shader map; 0 when the shader map was already in memory, as it is
	 * while an earlier snapshot of it is alive. Then nothing is compiled either, and every record's times are 0.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	float TranslationSeconds = 0.0f;

	virtual void BeginDestroy() override;

	/** Kept for GetShaderSourceAsync; null when the compile failed. */
	TRefCountPtr<FMaterialShaderMap> CompiledShaderMap;
};

/** Awaitable result of UMaterialEditorSubsystem::CompileShaderMapAsync. */
UCLASS(MinimalAPI)
class UMaterialShaderMapResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	bool SetValue(UMaterialShaderMapSnapshot* InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(TObjectPtr<UMaterialShaderMapSnapshot>(InValue), Value);
	}

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UMaterialShaderMapSnapshot> Value;
};

/**
 * Lists, compiles and reads the shaders of any material interface, for any shader platform this editor can compile for.
 *
 * Every function takes a UMaterial, a UMaterialInstanceConstant or a UMaterialInstanceDynamic. An instance compiles
 * with the shader map of its shader map owner: itself if it has its own static permutation (static switches, base
 * property overrides, material layers), otherwise its nearest parent that has one, ending at the base material.
 * Platform is a name from GetShaderPlatforms, or None for the running platform. QualityLevel Default is the shader map
 * the cook builds for that platform (see EMaterialEditingQualityLevel).
 */
UCLASS(MinimalAPI)
class UMaterialEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	UE_API UMaterialEditorSubsystem();
	UE_API virtual ~UMaterialEditorSubsystem() override;

	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;

	/**
	 * The shader platforms this editor can compile materials for, as data-driven names, including custom shader platforms:
	 * the running platform, and those of the platforms the project targets whose shader format is installed. Unlike the
	 * Platform Stats panel, it leaves out preview platforms, whose shader layout is not the one the cook builds.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|ShaderQuery")
	UE_API TArray<FName> GetShaderPlatforms() const;

	/** The platform the editor renders with: what a Platform of None means. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|ShaderQuery")
	UE_API FName GetRunningShaderPlatform() const;

	/**
	 * Every shader the shader map of Material for Platform and QualityLevel holds: each mesh material shader (one per
	 * vertex factory, shader type and permutation), each material shader, and each stage of each shader pipeline. The
	 * material is only translated, not compiled, so this is quick.
	 * Raises, and returns an empty list, if Material is null, the platform is unknown, or translation fails (with its
	 * first error).
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|ShaderQuery")
	UE_API TArray<FMaterialShaderId> ListShaders(UMaterialInterface* Material, FName Platform = NAME_None, EMaterialEditingQualityLevel QualityLevel = EMaterialEditingQualityLevel::Default);

	/**
	 * Translates Material for Platform and QualityLevel, without compiling shaders, and returns the generated material
	 * source and, when the new translator ran, its IR text. Every platform from GetShaderPlatforms has IR text.
	 * Raises, and returns an empty result, if Material is null, the platform is unknown, or translation fails (with its
	 * first error).
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|ShaderQuery")
	UE_API FMaterialTranslation GetMaterialTranslation(UMaterialInterface* Material, FName Platform = NAME_None, EMaterialEditingQualityLevel QualityLevel = EMaterialEditingQualityLevel::Default);

	/**
	 * Compiles the shader map of Material for Platform and QualityLevel and completes with a MaterialShaderMapSnapshot of
	 * it. A shader compile failure still completes, with the errors in compile_errors and no shaders. Completes with an
	 * error ("material changed during compile") if the material, or anything its shader map depends on, is edited,
	 * reparented or deleted before the compile finishes. Cancelling the call through the cancellation token its dispatcher
	 * installed (as a tool call has) cancels the compile; cancelling a Python task that awaits a direct call does not, and
	 * the compile runs to its end. Nothing is saved or dirtied.
	 * Raises, and returns None, if Material is null or the platform is unknown.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|ShaderQuery")
	UE_API UMaterialShaderMapResult* CompileShaderMapAsync(UMaterialInterface* Material, FName Platform = NAME_None, EMaterialEditingQualityLevel QualityLevel = EMaterialEditingQualityLevel::Default);

	/**
	 * Evaluates Material on the running platform and writes OutPath (RGBA float32 EXR, uncompressed, linear, unclamped) and
	 * a .png beside it (8-bit sRGB, clamped). RGB only, A = 1. Completes with OutPath. View picks what is drawn:
	 * Flat evaluates output OutputIndex of Expression in UV space, like the node preview, with the material's own
	 * translator. A scalar is written to R, with G = B = 0; to see a node's alpha, evaluate its A output. To see a material
	 * output, evaluate the node wired into it. The quad spans UV 0-1 in every UV channel, vertex color is white, and the
	 * node is drawn on an unlit surface, so a value that depends on the scene is out of scope; a light function is drawn
	 * opaque. Expression must be in the graph of Material's base material; for a node inside a material function, pass the
	 * function call.
	 * Thumbnail renders the whole material, lit, on the Content Browser thumbnail scene's default sphere, camera and
	 * lights, ignoring the material's own thumbnail settings, with fixed exposure (EV100 0) and no temporal or post
	 * effects, so the same arguments give the same pixels. Expression and OutputIndex are ignored. Only Surface materials
	 * can be rendered. The material is rendered with static mesh usage without setting it on the asset.
	 * In both views time is frozen at Time, textures are fully streamed, static switches take Material's values, and
	 * parameters Material's values and then Parameters, for this evaluation only. Nothing is saved or dirtied.
	 * Raises, and returns None, if Material is null, OutPath does not end in .exr, Size is outside 1-4096, the material's
	 * domain is not Surface, DeferredDecal, LightFunction or UI (Flat) or not Surface (Thumbnail), a parameter name is
	 * unknown or static, or, for Flat, Expression is outside the base material's graph or OutputIndex is not one of its
	 * outputs. Completes with an error if the material fails to translate, a shader fails to compile, the material changes
	 * during the compile or its textures do not finish streaming.
	 */
	UFUNCTION(Category = "MaterialEditing|ShaderQuery", meta = (PythonCallable, OutputIndex = "0", Size = "256", Time = "0.0", Parameters = "()", View = "Flat"))
	UE_API UAsyncFunctionResultString* EvaluateExpressionAsync(UMaterialInterface* Material, UMaterialExpression* Expression, const FString& OutPath, int32 OutputIndex, int32 Size, float Time, const FMaterialParameterOverrides& Parameters, EMaterialEvaluationView View = EMaterialEvaluationView::Flat);

private:
	TUniquePtr<UE::MaterialEditor::ShaderQuery::FCompiles> Compiles;
};

#undef UE_API
