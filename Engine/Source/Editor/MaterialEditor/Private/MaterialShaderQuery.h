// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "MaterialEditorSubsystem.h"
#include "MaterialShared.h"
#include "Materials/MaterialShaderCompileTimes.h"
#include "RHIShaderPlatform.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/GCObject.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

class ITargetPlatform;
class UAsyncFunctionResult;
class UMaterial;
class UMaterialInterface;

/** The shader query behind UMaterialEditorSubsystem. */
namespace UE::MaterialEditor::ShaderQuery
{
	namespace Private
	{
		class FShaderQueryMaterialResource;
	}

	/** The error a compile completes with when its material, or anything its shader map depends on, changed during it. */
	extern const TCHAR* const MaterialChangedError;

	/** Data-driven names of the shader platforms this editor can compile materials for, custom shader platforms included. */
	TArray<FName> GetShaderPlatformNames();

	FName GetPlatformName(EShaderPlatform Platform);

	/** The editor's material quality level. */
	EMaterialQualityLevel::Type GetActiveQualityLevel();

	EMaterialEditingQualityLevel ToScriptQualityLevel(EMaterialQualityLevel::Type QualityLevel);

	/** Resolves Name to a platform from GetShaderPlatformNames, or NAME_None to the running platform; raises a script error naming it and returns false if it is not one. */
	bool ResolvePlatform(FName Name, EShaderPlatform& OutPlatform);

	/**
	 * Resolves QualityLevel for the shader map of Owner on Platform: an explicit level is itself, Default the resource the
	 * cook builds to serve the editor's quality level (GetMaterialQualityLevelForCooking): that level when Owner's quality
	 * switches or overrides use it, otherwise the quality-less resource (EMaterialQualityLevel::Num).
	 * Raises a script error and returns false if QualityLevel is not a quality level.
	 */
	bool ResolveQualityLevel(UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialEditingQualityLevel QualityLevel, EMaterialQualityLevel::Type& OutQualityLevel);

	/** Text for a resolved quality level in messages: "High", or "Default" for the quality-less resource. */
	FString DescribeQualityLevel(EMaterialQualityLevel::Type QualityLevel);

	/** The material or material instance whose shader map Material renders with (see UMaterialEditorSubsystem). */
	UMaterialInterface* GetShaderMapOwner(UMaterialInterface* Material);

	/** The target platform the cook compiles Platform's shaders for, or null if none is installed (then results are the editor's shader map). */
	const ITargetPlatform* GetTargetPlatform(EShaderPlatform Platform);

	/** Lists the shader map layout of Owner by translating it. Returns false, with the first translation error in OutError, if translation fails. */
	bool ListShaders(UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, TArray<FMaterialShaderId>& OutShaders, FString& OutError);

	/**
	 * Translates Owner for Platform and QualityLevel and fills OutTranslation's source, IR text and translator. Returns
	 * false, with the first translation error in OutError, if translation fails.
	 */
	bool TranslateMaterial(UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, FMaterialTranslation& OutTranslation, FString& OutError);

	/** One compile of a material resource and the await waiting for it. */
	struct FCompileRecord
	{
		TObjectPtr<UAsyncFunctionResult> Result;
		/** The material the compile was asked for. */
		TWeakObjectPtr<UMaterialInterface> Material;
		/** Runs when the compile finished and the material did not change during it. */
		TFunction<void(FCompileRecord& Record)> OnCompiled;
		TWeakObjectPtr<UMaterialInterface> Owner;
		TWeakObjectPtr<UMaterial> BaseMaterial;
		EShaderPlatform Platform = SP_NumPlatforms;
		EMaterialQualityLevel::Type QualityLevel = EMaterialQualityLevel::Num;
		const ITargetPlatform* TargetPlatform = nullptr;
		/** The id the compile started with: an edit to anything the shader map depends on changes it. */
		FMaterialShaderMapId ShaderMapId;
		/**
		 * The id of Owner's own shader map when the compile started. Resource's id does not change with the graph when
		 * Resource is a node preview, whose base material id is its own.
		 */
		FMaterialShaderMapId OwnerShaderMapId;
		/** Owned, deleted on the rendering thread. */
		FMaterial* Resource = nullptr;
		/** Resource, when it is a shader query's, whose per-shader times are recorded. Null for an evaluation. */
		Private::FShaderQueryMaterialResource* ShaderQueryResource = nullptr;
		/** Translation failed: the compile errors are the translation's and no shader was compiled. */
		bool bTranslationFailed = false;
		double StartSeconds = 0.0;
		/**
		 * Wall-clock time spent caching shaders until the compile was submitted: translating the material, which happens once
		 * the derived data cache lookup BeginCacheShaders starts has missed. 0 when the shader map was already in memory.
		 */
		double TranslationSeconds = 0.0;
		/** BeginCacheShaders has not finished yet; it finishes, translating, on a later tick. */
		bool bCachingShaders = false;
		/** The compiling shader map id whose per-shader times are being recorded, or 0. */
		uint32 RecordingCompilingId = 0;
		/** The per-shader times of the compile, once it finished. */
		TArray<FMaterialShaderCompileTime> CompileTimes;
		/** Why the compile failed, once it did; Result completes with it. */
		FString Error;
	};

	/** The compiles the subsystem runs, one per request, ticked until each finishes, fails or is cancelled. */
	class FCompiles : public FGCObject
	{
	public:
		virtual ~FCompiles() override;

		/** Compiles Owner's shader map for Platform and QualityLevel; Result completes with a UMaterialShaderMapSnapshot. */
		void CompileShaderMap(UMaterialInterface* Material, UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, UMaterialShaderMapResult* Result);

		/**
		 * Compiles Resource, which this takes ownership of and which must be set up for Owner on Platform. OnCompiled runs
		 * once it compiled and the material did not change during the compile.
		 */
		void CompileResource(FMaterial* Resource, UMaterialInterface* Material, UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, UAsyncFunctionResult* Result, TFunction<void(FCompileRecord& Record)>&& OnCompiled);

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override;

	private:
		void StartRecord(FMaterial* Resource, Private::FShaderQueryMaterialResource* ShaderQueryResource, UMaterialInterface* Material, UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, const ITargetPlatform* TargetPlatform, UAsyncFunctionResult* Result, TFunction<void(FCompileRecord& Record)>&& OnCompiled);
		bool Tick(float DeltaTime);
		static void DestroyResource(FCompileRecord& Record);
		static void StopRecordingCompileTimes(FCompileRecord& Record);
		static void FinishCachingShaders(FCompileRecord& Record);

		TArray<TUniquePtr<FCompileRecord>> Records;
		/**
		 * Records whose results Tick is completing, failed ones included: completing runs script code, which may start new
		 * compiles or collect garbage, so their results stay referenced until every one completed.
		 */
		TArray<TUniquePtr<FCompileRecord>> Completing;
		FTSTicker::FDelegateHandle TickerHandle;
	};
}
