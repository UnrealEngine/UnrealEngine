// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialToMIRVirtualTexture.h"
#include "Materials/Translation/MaterialModuleData.h"

#if WITH_EDITOR

#include "Engine/Texture.h"
#include "Engine/TextureCollection.h"
#include "MaterialCache/MaterialCacheAttribute.h"
#include "MaterialCache/MaterialCacheCodeGen.h"
#include "Materials/Material.h"
#include "Materials/Translation/MaterialEmitter.h"
#include "Materials/MaterialSharedPrivate.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRUserData.h"
#include "MIR/MIRValues.h"
#include "MaterialShared.h"
#include "Misc/MemStack.h"
#include "RenderUtils.h"
#include "ShaderCompiler.h"
#include "VT/RuntimeVirtualTexture.h"
#include "VT/VirtualTextureScalability.h"

namespace MaterialToMIR::VirtualTexture
{

namespace
{

// Identifies the backing protocol used by a virtual texture source.
enum class ESourceKind : uint8
{
	Texture,
	RuntimeTexture,
	AdaptiveRuntimeTexture,
	MeshPaint,
	IndirectCollection,
	MaterialCache,
};

// Descriptors for handles that have no HLSL type and are only valid through inlined externs.
struct FInlineOnlyUserType final : MIR::TUserType<FInlineOnlyUserType>
{
	explicit FInlineOnlyUserType(FStringView InSpelling)
		: Spelling(InSpelling)
	{
	}

	virtual FString GetSpelling() const override
	{
		return FString(Spelling);
	}

private:
	FStringView Spelling;
};

// Describes a MIR virtual texture user type and its source protocol.
struct FVirtualTextureType final : MIR::TUserType<FVirtualTextureType>
{
	FVirtualTextureType(FStringView InSpelling, ESourceKind InKind)
		: Kind(InKind)
		, Spelling(InSpelling)
	{
	}

	virtual FString GetSpelling() const override
	{
		return FString(Spelling);
	}

	ESourceKind Kind;

private:
	FStringView Spelling;
};

// Describes the ABuffer user type associated with one MaterialCache stack.
struct FMaterialCacheABufferType final : MIR::TUserType<FMaterialCacheABufferType>
{
	explicit FMaterialCacheABufferType(int32 InStackIndex)
		: StackIndex(InStackIndex)
		, Spelling(FString::Printf(TEXT("FMaterialCacheABuffer_%d"), InStackIndex))
	{
	}

	virtual FString GetSpelling() const override
	{
		return Spelling;
	}

	virtual FStringView GetHLSLSpelling() const override
	{
		return Spelling;
	}

	int32 StackIndex;

private:
	// Built once so HLSL printing can return a view without allocating.
	FString Spelling;
};

// Stores analysis results needed to lower one virtual texture source.
struct FSourceAnalysis
{
	ESourceKind Kind = ESourceKind::Texture;
	int32 TextureUniformIndex = INDEX_NONE;
	int32 TextureReferenceIndex = INDEX_NONE;
	int32 PreknownLayerIndex = INDEX_NONE;
	int32 PreknownPageTableIndex = INDEX_NONE;
	int32 PreallocatedStackTextureIndex = INDEX_NONE;
	int32 CollectionUniformIndex = INDEX_NONE;
	int32 CollectionTypePrefixIndex = INDEX_NONE;
	int32 MaterialCacheStackIndex = INDEX_NONE;
	int32 MaterialCacheLayerIndex = INDEX_NONE;
	const MIR::FValue* MaterialCacheTagOffset{};
	const UObject* PreallocatedSourceKey{};
};

// Stores the canonical page-table lookup and allocation state for one VT stack.
struct FVTStackEntry
{
	MIR::FValue* TexCoord{};
	MIR::FValue* MipValue{};
	MIR::FValue* SourceKey{};
	MIR::FValue* CanonicalRead{};
	const MIR::FValue* MaterialCacheTagOffset{};
	const UObject* PreallocatedSourceKey{};
	TArray<const MIR::FValue*, TInlineAllocator<VIRTUALTEXTURE_SPACE_MAXLAYERS>> ReservedTextureSources;
	TextureAddress AddressU = TA_MAX;
	TextureAddress AddressV = TA_MAX;
	ETextureMipValueMode MipValueMode = TMVM_None;
	ESourceKind Kind = ESourceKind::Texture;
	float AspectRatio = 1.0f;
	int32 PreallocatedStackTextureIndex = INDEX_NONE;
	int32 MaterialCacheStackIndex = INDEX_NONE;
	int32 UniformExpressionStackIndex = INDEX_NONE;
	bool bGenerateFeedback = false;
	bool bIsAdaptive = false;
};

// Owns all VT and MaterialCache state that lives for one MIR translation.
struct FTranslationData
{
	TMap<const MIR::FValue*, FSourceAnalysis> Sources;
	TArray<FVTStackEntry> VTStacks;
	TArray<FMaterialCacheTagLayout> MaterialCacheLayouts;
	TArray<MIR::FValue*> PendingMaterialCacheOutputs;
	TArray<MIR::FValue*> PendingMaterialCacheErrors;
	TArray<const FMaterialCacheABufferType*> MaterialCacheABufferTypes;
	TArray<FMaterialParameterInfo> MaterialCacheFieldParameters;
	int32 NextVirtualCollectionTypePrefix = 0;
};

// Keep one stable descriptor address for every user type emitted by the module.
static const FVirtualTextureType GVirtualTextureType{ TEXTVIEW("VirtualTexture"), ESourceKind::Texture };
static const FVirtualTextureType GRuntimeVirtualTextureType{ TEXTVIEW("RuntimeVirtualTexture"), ESourceKind::RuntimeTexture };
static const FVirtualTextureType GAdaptiveRuntimeVirtualTextureType{ TEXTVIEW("AdaptiveRuntimeVirtualTexture"), ESourceKind::AdaptiveRuntimeTexture };
static const FVirtualTextureType GMeshPaintVirtualTextureType{ TEXTVIEW("MeshPaintVirtualTexture"), ESourceKind::MeshPaint };
static const FInlineOnlyUserType GVirtualTextureCollectionType{ TEXTVIEW("VirtualTextureCollection") };
static const FVirtualTextureType GIndirectVirtualTextureType{ TEXTVIEW("IndirectVirtualTexture"), ESourceKind::IndirectCollection };
static const FVirtualTextureType GMaterialCacheVirtualTextureType{ TEXTVIEW("MaterialCacheVirtualTexture"), ESourceKind::MaterialCache };
static const MIR::FNamedUserType GVTPageTableResultType{ TEXTVIEW("VTPageTableResult") };
static const MIR::FNamedUserType GMaterialCacheFieldType{ TEXTVIEW("FMaterialCacheField") };

// Returns the source protocol carried by a virtual texture user type.
static ESourceKind GetSourceKind(MIR::FType Type)
{
	const FVirtualTextureType* VirtualTextureType = Type.AsUserType<FVirtualTextureType>();
	check(VirtualTextureType);
	return VirtualTextureType->Kind;
}

// Registers a newly emitted source and derives its protocol from its result type.
static FSourceAnalysis& RegisterSource(FMaterialEmitter& Em, MIR::FValueRef Source)
{
	FSourceAnalysis& Analysis = Em.ModuleUserData().GetOrSetNew<FTranslationData>().Sources.FindOrAdd(Source);
	Analysis.Kind = GetSourceKind(Source->Type);
	return Analysis;
}

// Finds the analysis record for a source after unwrapping side effects.
static const FSourceAnalysis* FindSourceAnalysis(const MIR::FModule& Module, const MIR::FValue* Source)
{
	const FTranslationData* Data = Module.UserData().Get<FTranslationData>();
	return Data ? Data->Sources.Find(Source ? Source->GetUnderlyingValue() : nullptr) : nullptr;
}

// Creates or returns the current extern's source record with an explicit protocol.
static FSourceAnalysis& AddSourceAnalysis(MIR::FExternAnalysisContext& Context, ESourceKind Kind)
{
	FSourceAnalysis& Analysis = Context.Module->UserData().GetOrSetNew<FTranslationData>().Sources.FindOrAdd(Context.Extern_Internal);
	Analysis.Kind = Kind;
	return Analysis;
}

// Creates or returns the current extern's source record using its result type.
static FSourceAnalysis& AddSourceAnalysis(MIR::FExternAnalysisContext& Context)
{
	return AddSourceAnalysis(Context, GetSourceKind(Context.Extern_Internal->Type));
}

// Converts a MIR stage into the matching material shader-frequency bit.
static EShaderFrequencyMask StageToShaderFrequencyMask(MIR::EStage Stage)
{
	switch (Stage)
	{
		case MIR::Stage_Vertex: return static_cast<EShaderFrequencyMask>(1u << SF_Vertex);
		case MIR::Stage_Pixel: return static_cast<EShaderFrequencyMask>(1u << SF_Pixel);
		case MIR::Stage_Compute: return static_cast<EShaderFrequencyMask>(1u << SF_Compute);
	}
	return static_cast<EShaderFrequencyMask>(0);
}

// Returns the material uniform-buffer name used by one MIR stage.
static const TCHAR* GetMaterialUniformBufferName(MIR::EStage Stage)
{
	return ::GetMaterialUBName(Stage);
}

// Converts a regular sampler type to its virtual-texture equivalent when one exists.
static EMaterialSamplerType PromoteSamplerType(EMaterialSamplerType SamplerType)
{
	switch (SamplerType)
	{
		case SAMPLERTYPE_Color: return SAMPLERTYPE_VirtualColor;
		case SAMPLERTYPE_Grayscale: return SAMPLERTYPE_VirtualGrayscale;
		case SAMPLERTYPE_Alpha: return SAMPLERTYPE_VirtualAlpha;
		case SAMPLERTYPE_Normal: return SAMPLERTYPE_VirtualNormal;
		case SAMPLERTYPE_Masks: return SAMPLERTYPE_VirtualMasks;
		case SAMPLERTYPE_LinearColor: return SAMPLERTYPE_VirtualLinearColor;
		case SAMPLERTYPE_LinearGrayscale: return SAMPLERTYPE_VirtualLinearGrayscale;
		default: return SamplerType;
	}
}

// Prints the four packed uniform words assigned to an indirect VT collection type.
static void PrintIndirectCollectionUniformArgs(MIR::FExternPrinterHLSL& Printer, int32 TypePrefixIndex)
{
	const FStringView UniformBuffer = GetMaterialUniformBufferName(Printer.Stage);
	for (int32 Index = 0; Index < 4; ++Index)
	{
		if (Index > 0)
		{
			Printer << TEXTVIEW(", ");
		}
		Printer << UniformBuffer << TEXTVIEW(".TextureCollectionPackedUniforms[(IndirectVirtualTextureUniformDWord4Count * ")
			<< TypePrefixIndex << TEXTVIEW(") + ") << Index << TEXT(']');
	}
}

// Registers one virtual texture parameter and returns its uniform-expression index.
static int32 RegisterVirtualTextureParameter(MIR::FExternAnalysisContext& Context, const MIR::FTextureUniform& Uniform, int32 TextureReferenceIndex, int32 VTLayerIndex)
{
	FMaterialModuleData& ModuleData = FMaterialModuleData::Get(*Context.Module);
	if (TextureReferenceIndex == INDEX_NONE)
	{
		Context.Errorf(TEXT("Could not resolve referenced texture '%s'."), *GetNameSafe(Uniform.Texture));
		return INDEX_NONE;
	}

	// Build the parameter metadata consumed by the uniform expression set.
	const FMaterialTextureParameterInfo TextureParameterInfo
	{
		.ParameterInfo = ModuleData.UniformSources.GetSource(&Uniform).ParameterInfo,
		.TextureIndex = TextureReferenceIndex,
		.SamplerSource = SSM_FromTextureAsset,
		.VirtualTextureLayerIndex = static_cast<uint8>(VTLayerIndex),
		.bResolvedHalfPrecision = IsLDRSamplerType(ModuleData.UniformSources.GetSamplerType(&Uniform)) && !IsHDRTexture(Uniform.Texture),
	};

	// Reuse or allocate the virtual texture parameter slot.
	return ModuleData.CompilationOutput.UniformExpressionSet.FindOrAddTextureParameter(EMaterialTextureParameterType::Virtual, TextureParameterInfo);
}

// Wraps a texture uniform as a typed virtual texture source.
struct FVirtualTextureSourceExtern
{
	MIR::FType Type;
	int16 VTLayerIndex;
	uint16 VTPageTableIndex;
	int16 AnalysisTextureUniformIndex;

	// Describes the source result type and its inline lowering requirements.
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("VirtualTextureSource"),
			.Type = Type,
			.Flags = MIR::EExternFlags::ForceInline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
		};
	}

	// Registers the texture parameter and records the indices needed by VT lowering.
	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		// Resolve the texture uniform supplied by the source extern.
		const MIR::FTextureUniform* Uniform = Context.GetArgument(0)->As<MIR::FTextureUniform>();
		check(Uniform);

		// Resolve the texture's index in the material's referenced-texture list.
		FMaterialModuleData& ModuleData = FMaterialModuleData::Get(*Context.Module);
		const int32 TextureReferenceIndex = ModuleData.ResolveTextureIndex(Uniform->Texture);

		// Register the texture parameter and mirror its analysis index onto the uniform.
		const int32 UniformLayerIndex = VTLayerIndex == INDEX_NONE ? UINT8_MAX : VTLayerIndex;
		const int32 UniformIndex = RegisterVirtualTextureParameter(Context, *Uniform, TextureReferenceIndex, UniformLayerIndex);
		AnalysisTextureUniformIndex = UniformIndex;
		ModuleData.UniformSources.SetUniformIndex(Uniform, UniformIndex);

		// Store the resolved uniform and preallocated-stack metadata on the source.
		FSourceAnalysis& Analysis = AddSourceAnalysis(Context);
		Analysis.TextureUniformIndex = UniformIndex;
		Analysis.TextureReferenceIndex = TextureReferenceIndex;
		Analysis.PreknownLayerIndex = VTLayerIndex;
		Analysis.PreknownPageTableIndex = VTPageTableIndex;
		Analysis.PreallocatedStackTextureIndex = VTLayerIndex == INDEX_NONE ? INDEX_NONE : TextureReferenceIndex;
	}

	// Marks the texture parameter as used by the analyzed shader stage.
	void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
	{
		const FSourceAnalysis* Analysis = FindSourceAnalysis(*Context.Module, Context.Extern_Internal);
		if (Analysis && Analysis->TextureUniformIndex != INDEX_NONE)
		{
			FMaterialModuleData::Get(*Context.Module).CompilationOutput.UniformExpressionSet.AddTextureShaderFrequencyMask(EMaterialTextureParameterType::Virtual, Analysis->TextureUniformIndex, StageToShaderFrequencyMask(Stage));
		}
	}

	// Prints the physical texture bound for this source.
	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		check(AnalysisTextureUniformIndex != INDEX_NONE);
		Printer << GetMaterialUniformBufferName(Printer.Stage) << TEXTVIEW(".VirtualTexturePhysical_") << AnalysisTextureUniformIndex;
	}

	// Copies every field into the emitter's zero-initialized extern storage.
	void CopyTo(FVirtualTextureSourceExtern& Other) const
	{
		Other.Type = Type;
		Other.VTLayerIndex = VTLayerIndex;
		Other.VTPageTableIndex = VTPageTableIndex;
		Other.AnalysisTextureUniformIndex = AnalysisTextureUniformIndex;
	}
};

// Adapts a VT source to the Texture2D type expected by custom HLSL inputs.
struct FVirtualTextureCustomHLSLInputExtern
{
	// Describes the Texture2D view exposed to custom HLSL.
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("VirtualTextureCustomHLSLInput"),
			.Type = MIR::FType::MakeTexture2D(),
			.Flags = MIR::EExternFlags::ForceInline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
		};
	}

	// Prints the original VT source without changing its HLSL expression.
	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		Printer << Printer.Arg(0);
	}
};

// Represents the scene-provided MeshPaint virtual texture.
struct FMeshPaintTextureExtern
{
	// Describes the MeshPaint source type and inline lowering requirements.
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("MeshPaintVirtualTexture"),
			.Type = GetMeshPaintType(),
			.Flags = MIR::EExternFlags::ForceInline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
		};
	}

	// Registers the MeshPaint source for later stack analysis.
	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		AddSourceAnalysis(Context);
	}

	// Prints the scene MeshPaint physical texture binding.
	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		Printer << TEXTVIEW("Scene.MeshPaint.PhysicalTexture");
	}
};

// Wraps a virtual texture collection uniform and its generated binding indices.
struct FVirtualTextureCollectionExtern
{
	int16 AnalysisUniformIndex;
	int16 AnalysisTypePrefixIndex;

	// Describes the collection handle used by later collection operations.
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("VirtualTextureCollection"),
			.Type = MIR::FType::MakeUserType(&GVirtualTextureCollectionType),
			.Flags = MIR::EExternFlags::ForceInline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
		};
	}

	// Registers the collection parameter and assigns its generated uniform prefix.
	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		FMaterialModuleData& ModuleData = FMaterialModuleData::Get(*Context.Module);
		// Resolve the collection in the material's referenced-collection list.
		MIR::FTextureCollectionUniform* Uniform = Context.GetArgument(0)->As<MIR::FTextureCollectionUniform>();
		check(Uniform);
		UTextureCollection* Collection = Uniform->TextureCollection;
		const int32 TextureCollectionIndex = ModuleData.ResolveTextureCollectionIndex(Collection);
		if (TextureCollectionIndex == INDEX_NONE)
		{
			Context.Errorf(TEXT("Could not resolve referenced texture collection '%s'."), *GetNameSafe(Collection));
			return;
		}

		// Build the uniform-expression metadata for a virtual collection.
		FMaterialTextureCollectionParameterInfo Info;
		Info.ParameterInfo = ModuleData.UniformSources.GetSource(Uniform).ParameterInfo;
		Info.TextureCollectionIndex = TextureCollectionIndex;
		Info.bIsVirtualCollection = true;
		#if WITH_EDITORONLY_DATA
		Info.ShaderFrequencyMask = static_cast<EShaderFrequencyMask>(0);
		#endif

		// Register the collection and reserve a unique prefix for its packed uniforms.
		FTranslationData& Data = Context.Module->UserData().GetOrSetNew<FTranslationData>();
		FSourceAnalysis& Analysis = AddSourceAnalysis(Context, ESourceKind::IndirectCollection);
		Analysis.CollectionUniformIndex = ModuleData.CompilationOutput.UniformExpressionSet.FindOrAddTextureCollectionParameter(Info);
		Analysis.CollectionTypePrefixIndex = Data.NextVirtualCollectionTypePrefix++;
		AnalysisUniformIndex = Analysis.CollectionUniformIndex;
		AnalysisTypePrefixIndex = Analysis.CollectionTypePrefixIndex;
		ModuleData.IntegerEnvironmentDefines.Add(FName("TEXTURE_COLLECTION_PACKED_UNIFORMS"), 1);
	}

	// Marks the collection parameter as used by the analyzed shader stage.
	void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
	{
		const FSourceAnalysis* Analysis = FindSourceAnalysis(*Context.Module, Context.Extern_Internal);
		if (Analysis && Analysis->CollectionUniformIndex != INDEX_NONE)
		{
			FMaterialModuleData::Get(*Context.Module).CompilationOutput.UniformExpressionSet.AddTextureCollectionShaderFrequencyMask(Analysis->CollectionUniformIndex, StageToShaderFrequencyMask(Stage));
		}
	}

	// Prints the collection resource bound at the assigned uniform index.
	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		check(AnalysisUniformIndex != INDEX_NONE);
		Printer << GetMaterialUniformBufferName(Printer.Stage) << TEXTVIEW(".TextureCollection_") << AnalysisUniformIndex;
	}

	// Copies the analysis-assigned collection indices into extern storage.
	void CopyTo(FVirtualTextureCollectionExtern& Other) const
	{
		Other.AnalysisUniformIndex = AnalysisUniformIndex;
		Other.AnalysisTypePrefixIndex = AnalysisTypePrefixIndex;
	}
};

// Returns the collection extern behind a value after unwrapping side effects.
static const FVirtualTextureCollectionExtern* GetVirtualCollection(const MIR::FValue* Value)
{
	Value = Value ? Value->GetUnderlyingValue() : nullptr;
	return Value ? Value->AsExternDefinition<FVirtualTextureCollectionExtern>() : nullptr;
}

// Represents one virtual texture selected dynamically from a collection.
struct FIndirectVirtualTextureExtern
{
	// Describes the typed indirect virtual texture result.
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("IndirectVirtualTexture"),
			.Type = MIR::FType::MakeUserType(&GIndirectVirtualTextureType),
			.Flags = MIR::EExternFlags::ForceInline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
		};
	}

	// Copies the parent collection's binding indices onto the selected source.
	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		// Null when the collection failed analysis, which already reported the error.
		const FSourceAnalysis* CollectionAnalysis = FindSourceAnalysis(*Context.Module, Context.GetArgument(0));
		if (!CollectionAnalysis)
		{
			return;
		}
		const int32 UniformIndex = CollectionAnalysis->CollectionUniformIndex;
		const int32 TypePrefixIndex = CollectionAnalysis->CollectionTypePrefixIndex;
		FSourceAnalysis& Analysis = AddSourceAnalysis(Context);
		Analysis.CollectionUniformIndex = UniformIndex;
		Analysis.CollectionTypePrefixIndex = TypePrefixIndex;
	}

	// Prints the runtime collection lookup for the requested member index.
	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		const FVirtualTextureCollectionExtern* Collection = GetVirtualCollection(Printer.Arg(0));
		check(Collection);
		Printer << TEXTVIEW("LoadIndirectVirtualTexture(") << Printer.Arg(0) << TEXTVIEW(", GetIndirectVirtualTextureUniform(");
		PrintIndirectCollectionUniformArgs(Printer, Collection->AnalysisTypePrefixIndex);
		Printer << TEXTVIEW("), ") << Printer.Arg(1) << TEXT(')');
	}
};

// Represents the runtime element count of a virtual texture collection.
struct FVirtualTextureCollectionCountExtern
{
	// Describes the integer collection-count result.
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("VirtualTextureCollectionCount"),
			.Type = MIR::FType::MakeIntScalar(),
			.Flags = MIR::EExternFlags::ForceInline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
		};
	}

	// Prints the count lookup using the collection's packed uniforms.
	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		const FVirtualTextureCollectionExtern* Collection = GetVirtualCollection(Printer.Arg(0));
		check(Collection);
		Printer << TEXTVIEW("GetIndirectVirtualTextureCount(GetIndirectVirtualTextureUniform(");
		PrintIndirectCollectionUniformArgs(Printer, Collection->AnalysisTypePrefixIndex);
		Printer << TEXTVIEW("))");
	}
};

// Represents one physical layer of a MaterialCache virtual texture stack.
struct FMaterialCacheTextureExtern
{
	int32 StackIndex;
	int32 LayerIndex;

	// Describes the MaterialCache virtual texture result.
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("MaterialCacheVirtualTexture"),
			.Type = MIR::FType::MakeUserType(&GMaterialCacheVirtualTextureType),
			.Flags = MIR::EExternFlags::ForceInline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
		};
	}

	// Records the MaterialCache stack and layer selected by this source.
	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		FSourceAnalysis& Analysis = AddSourceAnalysis(Context);
		Analysis.MaterialCacheStackIndex = StackIndex;
		Analysis.MaterialCacheLayerIndex = LayerIndex;
	}

	// Prints the physical MaterialCache texture for the selected layer.
	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		Printer << GetMaterialUniformBufferName(Printer.Stage) << TEXTVIEW(".MaterialCacheTagPhysical_")
			<< StackIndex * static_cast<int32>(MaterialCacheMaxRuntimeLayers) + LayerIndex;
	}

	// Copies the selected stack and layer into extern storage.
	void CopyTo(FMaterialCacheTextureExtern& Other) const
	{
		Other.StackIndex = StackIndex;
		Other.LayerIndex = LayerIndex;
	}
};

// Binds a MaterialCache texture source to an optional tag descriptor offset.
struct FMaterialCacheBindingExtern
{
	int16 AnalysisStackIndex;
	int16 AnalysisLayerIndex;

	// Describes the bound MaterialCache virtual texture result.
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("MaterialCacheBinding"),
			.Type = MIR::FType::MakeUserType(&GMaterialCacheVirtualTextureType),
			.Flags = MIR::EExternFlags::ForceInline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
		};
	}

	// Copies source metadata and records the tag offset used for the cache lookup.
	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		// Read the stack and layer selected by the input texture.
		const FSourceAnalysis* TextureAnalysis = FindSourceAnalysis(*Context.Module, Context.GetArgument(0));
		check(TextureAnalysis);
		const int32 StackIndex = TextureAnalysis->MaterialCacheStackIndex;
		const int32 LayerIndex = TextureAnalysis->MaterialCacheLayerIndex;
		// Attach the texture selection and optional tag offset to the bound source.
		FSourceAnalysis& Analysis = AddSourceAnalysis(Context);
		Analysis.MaterialCacheStackIndex = StackIndex;
		Analysis.MaterialCacheLayerIndex = LayerIndex;
		Analysis.MaterialCacheTagOffset = Context.GetNumArguments() > 1 ? Context.GetArgument(1) : nullptr;
		AnalysisStackIndex = Analysis.MaterialCacheStackIndex;
		AnalysisLayerIndex = Analysis.MaterialCacheLayerIndex;
	}

	// Marks vertex-stage MaterialCache access on the selected tag stack.
	void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
	{
		if (Stage != MIR::Stage_Vertex)
		{
			return;
		}
		const FSourceAnalysis* Analysis = FindSourceAnalysis(*Context.Module, Context.Extern_Internal);
		if (Analysis && Analysis->MaterialCacheStackIndex != INDEX_NONE)
		{
			FMaterialModuleData::Get(*Context.Module).CompilationOutput.UniformExpressionSet.AddMaterialCacheTagStackShaderFrequencyMask(Analysis->MaterialCacheStackIndex, StageToShaderFrequencyMask(Stage));
		}
	}

	// Prints the tag-buffer entry selected by the explicit tag offset or the shaded primitive's own.
	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		Printer << GetMaterialUniformBufferName(Printer.Stage) << TEXTVIEW(".MaterialCacheTagBuffer_") << AnalysisStackIndex << TEXT('[');
		if (Printer.Arguments.Num() > 1)
		{
			Printer << Printer.Arg(1);
		}
		else
		{
			Printer << TEXTVIEW("GetMaterialCacheTagOffset(GetPrimitiveData(Parameters.PrimitiveId))");
		}
		Printer << TEXT(']');
	}

	// Copies the analysis-assigned MaterialCache indices into extern storage.
	void CopyTo(FMaterialCacheBindingExtern& Other) const
	{
		Other.AnalysisStackIndex = AnalysisStackIndex;
		Other.AnalysisLayerIndex = AnalysisLayerIndex;
	}
};

// Represents one virtual page-table lookup and its analyzed stack allocation.
struct FVTPageTableExtern
{
	TextureAddress AddressU;
	TextureAddress AddressV;
	ETextureMipValueMode MipValueMode;
	float AspectRatio;
	int16 AnalysisStackIndex;
	int16 VTStackIndex;
	uint8 bEnableFeedback : 1;
	uint8 bHasDerivatives : 1;
	uint8 bHasMipValue : 1;
	uint8 bIsAdaptive : 1;

	// Describes the page-table result consumed by VT samples.
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("VirtualTexturePageTable"),
			.Type = MIR::FType::MakeUserType(&GVTPageTableResultType),
			.Flags = MIR::EExternFlags::NoDifferentials | (UsesScreenSpaceDerivatives() ? MIR::EExternFlags::UsesScreenSpaceDerivatives : MIR::EExternFlags::None),
			.TextureCoordinateArgumentMask = (1u << 1) | (1u << 2) | (1u << 3),
		};
	}

	// Whether the lookup selects its mip level from screen-space derivatives, given neither a level nor derivatives (see ToHLSL).
	bool UsesScreenSpaceDerivatives() const
	{
		return MipValueMode != TMVM_MipLevel && MipValueMode != TMVM_Derivative && !bHasDerivatives;
	}

	// Allocates the uniform-expression VT stack and records its stage usage.
	void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
	{
		// Find the stack reserved during pre-analysis.
		FTranslationData& Data = Context.Module->UserData().GetOrSetNew<FTranslationData>();
		check(Data.VTStacks.IsValidIndex(AnalysisStackIndex));
		FVTStackEntry& Stack = Data.VTStacks[AnalysisStackIndex];
		FUniformExpressionSet& UniformExpressionSet = FMaterialModuleData::Get(*Context.Module).CompilationOutput.UniformExpressionSet;
		// Allocate the uniform-expression stack on its first analyzed stage.
		if (Stack.UniformExpressionStackIndex == INDEX_NONE)
		{
			const FSourceAnalysis* Source = FindSourceAnalysis(*Context.Module, Context.GetArgument(0));
			check(Source);
			Stack.PreallocatedStackTextureIndex = Source->PreallocatedStackTextureIndex;
			Stack.UniformExpressionStackIndex = UniformExpressionSet.AddVTStack(Source->PreallocatedStackTextureIndex);
		}
		// Store the final stack index and mark this stage as a consumer.
		VTStackIndex = IntCastChecked<int16>(Stack.UniformExpressionStackIndex);
		UniformExpressionSet.AddVTStackShaderFrequencyMask(VTStackIndex, StageToShaderFrequencyMask(Stage));
	}

	// Prints the page-table lookup selected by source kind and mip mode.
	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		using namespace MIR::PrintTokens;

		// Select the page-table function variant for adaptation and mip inputs.
		Printer << TEXTVIEW("TextureLoadVirtualPageTable");
		if (bIsAdaptive)
		{
			Printer << TEXTVIEW("Adaptive");
		}
		if (MipValueMode == TMVM_MipLevel)
		{
			Printer << TEXTVIEW("Level");
		}
		else if (MipValueMode == TMVM_Derivative || bHasDerivatives)
		{
			Printer << TEXTVIEW("Grad");
		}

		// Print the page-table resources supplied by the source protocol.
		const FSourceAnalysis* Source = FindSourceAnalysis(*Printer.Module, Printer.Arg(0));
		check(Source);
		const FStringView UniformBuffer = GetMaterialUniformBufferName(Printer.Stage);
		Printer << BeginArgs << ListSeparator;
		if (Source->Kind == ESourceKind::IndirectCollection)
		{
			Printer << UniformBuffer << TEXTVIEW(".TextureCollectionPageTable_") << Source->CollectionTypePrefixIndex
				<< ListSeparator << TEXTVIEW("UnpackIndirectVirtualTexturePageTableUniform(") << Printer.Arg(0)
				<< TEXTVIEW(", GetIndirectVirtualTextureUniform(");
			PrintIndirectCollectionUniformArgs(Printer, Source->CollectionTypePrefixIndex);
			Printer << TEXTVIEW(").PackedPageTableUniform[0], GetIndirectVirtualTextureUniform(");
			PrintIndirectCollectionUniformArgs(Printer, Source->CollectionTypePrefixIndex);
			Printer << TEXTVIEW(").PackedPageTableUniform[1])");
		}
		else if (Source->Kind == ESourceKind::MaterialCache)
		{
			Printer << UniformBuffer << TEXTVIEW(".MaterialCacheTagPageTable0_") << Source->MaterialCacheStackIndex
				<< ListSeparator << TEXTVIEW("MaterialCacheUnpackPageTableUniform(") << Printer.Arg(0) << TEXTVIEW(".PackedUniform)");
		}
		else
		{
			Printer << TEXTVIEW("VIRTUALTEXTURE_PAGETABLE_") << static_cast<int32>(VTStackIndex)
				<< ListSeparator << TEXTVIEW("VTPageTableUniform_Unpack(VIRTUALTEXTURE_PAGETABLE_UNIFORM_")
				<< static_cast<int32>(VTStackIndex) << TEXTVIEW(")");
		}

		// Append coordinates and address modes shared by every source protocol.
		Printer << ListSeparator << Printer.Arg(1)
			<< ListSeparator << FStringView(UE::MaterialTranslatorUtils::GetVTAddressMode(AddressU))
			<< ListSeparator << FStringView(UE::MaterialTranslatorUtils::GetVTAddressMode(AddressV));

		// Append the derivatives, level, or bias required by the selected mip mode.
		switch (MipValueMode)
		{
			case TMVM_None:
			case TMVM_MipBias:
				if (bHasDerivatives)
				{
					Printer << ListSeparator << Printer.Arg(2) << ListSeparator << Printer.Arg(3);
				}
				else
				{
					Printer << ListSeparator;
					if (bHasMipValue)
					{
						Printer << Printer.Arg(4);
					}
					else
					{
						Printer << 0.0f;
					}
				}
				break;
			case TMVM_MipLevel:
				Printer << ListSeparator << Printer.Arg(4);
				break;
			case TMVM_Derivative:
				Printer << ListSeparator << Printer.Arg(2) << ListSeparator << Printer.Arg(3);
				break;
			default:
				checkNoEntry();
				break;
		}

		// Append screen position and feedback only for lookup variants that use them.
		if (MipValueMode != TMVM_MipLevel)
		{
			Printer << ListSeparator << TEXTVIEW("Parameters.SvPosition.xy");
		}
		if (bEnableFeedback && (Printer.Stage == MIR::Stage_Pixel || Printer.Stage == MIR::Stage_Compute))
		{
			Printer << ListSeparator << TEXTVIEW("Parameters.VirtualTextureFeedback");
		}
		Printer << EndArgs;
	}

	// Copies page-table configuration and analysis results into extern storage.
	void CopyTo(FVTPageTableExtern& Other) const
	{
		Other.AddressU = AddressU;
		Other.AddressV = AddressV;
		Other.MipValueMode = MipValueMode;
		Other.AspectRatio = AspectRatio;
		Other.AnalysisStackIndex = AnalysisStackIndex;
		Other.VTStackIndex = VTStackIndex;
		Other.bEnableFeedback = bEnableFeedback;
		Other.bHasDerivatives = bHasDerivatives;
		Other.bHasMipValue = bHasMipValue;
		Other.bIsAdaptive = bIsAdaptive;
	}
};

// Finds a compatible VT stack that can share this page-table lookup.
static int32 FindVTStack(const FTranslationData& Data, const FVTPageTableExtern& PageTable, TConstArrayView<MIR::FValue*> Arguments, const FSourceAnalysis& SourceAnalysis)
{
	// Use the source value as part of the key only for indirect collections.
	const MIR::FValue* Source = Arguments[0];
	const MIR::FValue* SourceKey = SourceAnalysis.Kind == ESourceKind::IndirectCollection ? Source : nullptr;
	// Scan for a stack with matching lookup inputs, source policy, and free layers.
	for (int32 StackIndex = 0; StackIndex < Data.VTStacks.Num(); ++StackIndex)
	{
		const FVTStackEntry& Stack = Data.VTStacks[StackIndex];
		const bool bStackIsFull =
			Stack.ReservedTextureSources.Num() >= VIRTUALTEXTURE_SPACE_MAXLAYERS
			&& !Stack.ReservedTextureSources.Contains(Source);
		if (!bStackIsFull
			&& Stack.Kind == SourceAnalysis.Kind
			&& Stack.SourceKey == SourceKey
			&& Stack.TexCoord == Arguments[1]
			&& Stack.AddressU == PageTable.AddressU
			&& Stack.AddressV == PageTable.AddressV
			&& Stack.MipValue == (PageTable.bHasMipValue ? Arguments[4] : nullptr)
			&& Stack.MipValueMode == PageTable.MipValueMode
			&& Stack.bIsAdaptive == PageTable.bIsAdaptive
			&& Stack.AspectRatio == PageTable.AspectRatio
			&& Stack.PreallocatedSourceKey == SourceAnalysis.PreallocatedSourceKey
			&& Stack.MaterialCacheStackIndex == SourceAnalysis.MaterialCacheStackIndex
			&& Stack.MaterialCacheTagOffset == SourceAnalysis.MaterialCacheTagOffset)
		{
			return StackIndex;
		}
	}
	return INDEX_NONE;
}

// Reuses or creates the VT stack needed by a page-table extern.
static int32 ReserveVTStack(MIR::FExternPreAnalysisContext& Context, MIR::FExtern& PageTableExtern, FVTPageTableExtern& PageTable)
{
	// Read the page-table inputs and their source analysis.
	FTranslationData& Data = Context.Module->UserData().GetOrSetNew<FTranslationData>();
	TConstArrayView<MIR::FValue*> Arguments = PageTableExtern.GetArguments();
	const FSourceAnalysis* SourceAnalysis = FindSourceAnalysis(*Context.Module, Arguments[0]);
	check(SourceAnalysis);

	// Reuse a compatible stack and reserve a layer for this source.
	const int32 ExistingStackIndex = FindVTStack(Data, PageTable, Arguments, *SourceAnalysis);
	if (ExistingStackIndex != INDEX_NONE)
	{
		FVTStackEntry& Stack = Data.VTStacks[ExistingStackIndex];
		Stack.ReservedTextureSources.AddUnique(Arguments[0]);
		PageTable.AnalysisStackIndex = IntCastChecked<int16>(ExistingStackIndex);
		return ExistingStackIndex;
	}

	// Create a stack keyed by every value that changes page-table behavior.
	FVTStackEntry& Stack = Data.VTStacks.AddDefaulted_GetRef();
	Stack.TexCoord = Arguments[1];
	Stack.MipValue = PageTable.bHasMipValue ? Arguments[4] : nullptr;
	Stack.SourceKey = SourceAnalysis->Kind == ESourceKind::IndirectCollection ? Arguments[0] : nullptr;
	Stack.CanonicalRead = &PageTableExtern;
	Stack.MaterialCacheTagOffset = SourceAnalysis->MaterialCacheTagOffset;
	Stack.ReservedTextureSources.Add(Arguments[0]);
	Stack.AddressU = PageTable.AddressU;
	Stack.AddressV = PageTable.AddressV;
	Stack.MipValueMode = PageTable.MipValueMode;
	Stack.Kind = SourceAnalysis->Kind;
	Stack.AspectRatio = PageTable.AspectRatio;
	Stack.PreallocatedSourceKey = SourceAnalysis->PreallocatedSourceKey;
	Stack.PreallocatedStackTextureIndex = SourceAnalysis->PreallocatedStackTextureIndex;
	Stack.MaterialCacheStackIndex = SourceAnalysis->MaterialCacheStackIndex;
	Stack.bIsAdaptive = PageTable.bIsAdaptive;

	// Publish the new stack index on the page-table extern.
	const int32 StackIndex = Data.VTStacks.Num() - 1;
	PageTable.AnalysisStackIndex = IntCastChecked<int16>(StackIndex);
	return StackIndex;
}

// Prints the material sampler post-processing call that wraps a VT sample.
static void PrintSamplerProcessingPrefix(MIR::FExternPrinterHLSL& Printer, EMaterialSamplerType SamplerType, bool& bOutNeedsSuffix)
{
	bOutNeedsSuffix = true;
	switch (SamplerType)
	{
		case SAMPLERTYPE_External: Printer << TEXTVIEW("ProcessMaterialExternalTextureLookup("); break;
		case SAMPLERTYPE_Color: Printer << TEXTVIEW("ProcessMaterialColorTextureLookup("); break;
		case SAMPLERTYPE_VirtualColor: Printer << TEXTVIEW("ProcessMaterialVirtualColorTextureLookup("); break;
		case SAMPLERTYPE_LinearColor:
		case SAMPLERTYPE_VirtualLinearColor: Printer << TEXTVIEW("ProcessMaterialLinearColorTextureLookup("); break;
		case SAMPLERTYPE_Alpha:
		case SAMPLERTYPE_VirtualAlpha:
		case SAMPLERTYPE_DistanceFieldFont: Printer << TEXTVIEW("ProcessMaterialAlphaTextureLookup("); break;
		case SAMPLERTYPE_Grayscale:
		case SAMPLERTYPE_VirtualGrayscale: Printer << TEXTVIEW("ProcessMaterialGreyscaleTextureLookup("); break;
		case SAMPLERTYPE_LinearGrayscale:
		case SAMPLERTYPE_VirtualLinearGrayscale: Printer << TEXTVIEW("ProcessMaterialLinearGreyscaleTextureLookup("); break;
		case SAMPLERTYPE_Normal: Printer << TEXTVIEW("UnpackNormalMap("); break;
		case SAMPLERTYPE_VirtualNormal: Printer << TEXTVIEW("UnpackNormalMapVT("); break;
		case SAMPLERTYPE_Masks:
		case SAMPLERTYPE_VirtualMasks:
		case SAMPLERTYPE_Data: bOutNeedsSuffix = false; break;
		default: checkNoEntry(); break;
	}
}

// Represents one physical VT sample driven by a page-table lookup.
struct FVirtualTextureSampleExtern
{
	EMaterialSamplerType SamplerType;
	ESamplerSourceMode SamplerSourceMode;
	int16 VTLayerIndex;
	MIR::EExternOutputPrecision OutputPrecision;
	uint8 bUseAnisoSampler : 1;
	uint8 bPointSample : 1;

	// Describes the sampled float4 and its requested output precision.
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("VirtualTextureSample"),
			.Type = MIR::FType::MakeFloatVector(4),
			.Flags = MIR::EExternFlags::NoDifferentials | MIR::EExternFlags::Pure,
			.EstimatedTextureSamples = 1,
			.OutputPrecision = OutputPrecision,
		};
	}

	// Reserves a VT stack and canonicalizes equivalent page-table arguments.
	void PreAnalyze(MIR::FExternPreAnalysisContext& Context)
	{
		// Resolve the page-table extern passed to the sample.
		MIR::FValue* PageTableValue = Context.GetArgument(5);
		MIR::FExtern* PageTableExtern = PageTableValue->As<MIR::FExtern>();
		FVTPageTableExtern* PageTable = PageTableValue->AsExternDefinition<FVTPageTableExtern>();
		check(PageTableExtern && PageTable);

		// Reserve the matching VT stack and keep its canonical page-table read.
		FTranslationData& Data = Context.Module->UserData().GetOrSetNew<FTranslationData>();
		const int32 StackIndex = ReserveVTStack(Context, *PageTableExtern, *PageTable);
		FVTStackEntry& Stack = Data.VTStacks[StackIndex];
		// Keep canonical or already analyzed reads unchanged.
		if (Stack.CanonicalRead == PageTableValue)
		{
			return;
		}
		if ((PageTableValue->Flags & MIR::EValueFlags::AnalyzedInAllStagesMask) != MIR::EValueFlags::None)
		{
			return;
		}

		// Require matching analytical derivatives before sharing the page-table read.
		const MIR::FExtern* CanonicalExtern = Stack.CanonicalRead->As<MIR::FExtern>();
		check(CanonicalExtern);
		TConstArrayView<MIR::FValue*> CanonicalArguments = CanonicalExtern->GetArguments();
		TConstArrayView<MIR::FValue*> PageArguments = PageTableValue->As<MIR::FExtern>()->GetArguments();
		if (CanonicalArguments[2] != PageArguments[2] || CanonicalArguments[3] != PageArguments[3])
		{
			return;
		}

		// Merge feedback requirements and replace the argument with the canonical read.
		FVTPageTableExtern* CanonicalPageTable = Stack.CanonicalRead->AsExternDefinition<FVTPageTableExtern>();
		check(CanonicalPageTable);
		CanonicalPageTable->bEnableFeedback |= PageTable->bEnableFeedback;
		Context.SetArgument(5, Stack.CanonicalRead);
	}

	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		// Shared sources can accumulate precision requests until graph construction finishes.
		const MIR::EPrecisionFlags TexturePrecision = Context.GetArgument(0)->GetUnderlyingValue()->PrecisionFlags;
		if (EnumHasAnyFlags(TexturePrecision, MIR::EPrecisionFlags::FullRequested))
		{
			OutputPrecision = MIR::EExternOutputPrecision::Full;
		}
		else if (EnumHasAnyFlags(TexturePrecision, MIR::EPrecisionFlags::HalfRequested))
		{
			OutputPrecision = MIR::EExternOutputPrecision::Half;
		}
	}

	// Records stage usage, feedback, and the physical layer selected by the sample.
	void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
	{
		// Resolve the analyzed source and its canonical page-table stack.
		const FSourceAnalysis* Source = FindSourceAnalysis(*Context.Module, Context.GetArgument(0));
		check(Source);
		const FVTPageTableExtern* PageTable = Context.GetArgument(5)->AsExternDefinition<FVTPageTableExtern>();
		check(PageTable && PageTable->VTStackIndex != INDEX_NONE);
		// Mark pixel-stage feedback on the shared stack.
		FTranslationData& Data = Context.Module->UserData().GetOrSetNew<FTranslationData>();
		check(Data.VTStacks.IsValidIndex(PageTable->AnalysisStackIndex));
		Data.VTStacks[PageTable->AnalysisStackIndex].bGenerateFeedback |= PageTable->bEnableFeedback && Stage == MIR::Stage_Pixel;

		// Mark the texture parameter as used by this stage.
		FUniformExpressionSet& UniformExpressionSet = FMaterialModuleData::Get(*Context.Module).CompilationOutput.UniformExpressionSet;
		const EShaderFrequencyMask FrequencyMask = StageToShaderFrequencyMask(Stage);
		if (Source->TextureUniformIndex != INDEX_NONE)
		{
			UniformExpressionSet.AddTextureShaderFrequencyMask(EMaterialTextureParameterType::Virtual, Source->TextureUniformIndex, FrequencyMask);
		}

		// Reuse a preallocated layer, allocate a regular layer, or use layer zero for external sources.
		if (Source->PreknownLayerIndex != INDEX_NONE && Source->TextureUniformIndex != INDEX_NONE)
		{
			VTLayerIndex = IntCastChecked<int16>(Source->PreknownPageTableIndex);
			UniformExpressionSet.SetVTLayer(PageTable->VTStackIndex, Source->PreknownLayerIndex, Source->TextureUniformIndex);
		}
		else if (Source->TextureUniformIndex != INDEX_NONE)
		{
			int32 LayerIndex = UniformExpressionSet.GetVTStack(PageTable->VTStackIndex).FindLayer(Source->TextureUniformIndex);
			if (LayerIndex == INDEX_NONE)
			{
				LayerIndex = UniformExpressionSet.AddVTLayer(PageTable->VTStackIndex, Source->TextureUniformIndex);
			}
			VTLayerIndex = IntCastChecked<int16>(LayerIndex);
		}
		else
		{
			VTLayerIndex = 0;
		}
	}

	// Prints the physical texture sample and source-specific uniforms.
	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		using namespace MIR::PrintTokens;

		// Open the sampler-type post-processing expression.
		bool bNeedsProcessSuffix = false;
		PrintSamplerProcessingPrefix(Printer, SamplerType, bNeedsProcessSuffix);

		// Print the physical texture, sampler, page table, layer, and packed uniforms.
		const FSourceAnalysis* Source = FindSourceAnalysis(*Printer.Module, Printer.Arg(0));
		check(Source);
		const FStringView UniformBuffer = GetMaterialUniformBufferName(Printer.Stage);
		Printer << TEXTVIEW("TextureVirtualSample") << BeginArgs << ListSeparator;
		if (Source->Kind == ESourceKind::IndirectCollection)
		{
			const FStringView SharedSampler = bUseAnisoSampler
				? TEXTVIEW("View.SharedBilinearAnisoClampedSampler")
				: TEXTVIEW("View.SharedBilinearClampedSampler");
			Printer << UniformBuffer << TEXTVIEW(".TextureCollectionPhysical_") << Source->CollectionTypePrefixIndex
				<< TEXTVIEW(", GetMaterialSharedSampler(") << UniformBuffer << TEXTVIEW(".TextureCollectionSampler_")
				<< Source->CollectionTypePrefixIndex << TEXTVIEW(", ") << SharedSampler << TEXTVIEW(")")
				<< ListSeparator << Printer.Arg(5) << ListSeparator << 0 << ListSeparator
				<< TEXTVIEW("VTUniform_Unpack(GetIndirectVirtualTextureUniform(");
			PrintIndirectCollectionUniformArgs(Printer, Source->CollectionTypePrefixIndex);
			Printer << TEXTVIEW(").PackedUniform)");
		}
		else if (Source->Kind == ESourceKind::MeshPaint)
		{
			Printer << TEXTVIEW("Scene.MeshPaint.PhysicalTexture, View.SharedBilinearClampedSampler")
				<< ListSeparator << Printer.Arg(5) << ListSeparator << static_cast<int32>(VTLayerIndex)
				<< ListSeparator << TEXTVIEW("VTUniform_Unpack(Scene.MeshPaint.PackedUniform)");
		}
		else if (Source->Kind == ESourceKind::MaterialCache)
		{
			Printer << UniformBuffer << TEXTVIEW(".MaterialCacheTagPhysical_")
				<< Source->MaterialCacheStackIndex * static_cast<int32>(MaterialCacheMaxRuntimeLayers) + Source->MaterialCacheLayerIndex
				<< TEXTVIEW(", ") << (bPointSample ? TEXTVIEW("View.SharedPointClampedSampler") : TEXTVIEW("View.SharedBilinearClampedSampler"))
				<< ListSeparator << Printer.Arg(5) << ListSeparator << 0 << ListSeparator
				<< TEXTVIEW("VTUniform_Unpack(") << UniformBuffer << TEXTVIEW(".MaterialCacheTagPageTableUniform[")
				<< Source->MaterialCacheStackIndex << TEXTVIEW("])");
		}
		else
		{
			Printer << UniformBuffer << TEXTVIEW(".VirtualTexturePhysical_") << Source->TextureUniformIndex << TEXTVIEW(", ");
			if (SamplerSourceMode == SSM_FromTextureAsset)
			{
				Printer << UniformBuffer << TEXTVIEW(".VirtualTexturePhysical_") << Source->TextureUniformIndex << TEXTVIEW("Sampler");
			}
			else
			{
				const FStringView SharedSampler = bUseAnisoSampler
					? TEXTVIEW("View.SharedBilinearAnisoClampedSampler")
					: TEXTVIEW("View.SharedBilinearClampedSampler");
				Printer << TEXTVIEW("GetMaterialSharedSampler(") << UniformBuffer << TEXTVIEW(".VirtualTexturePhysical_")
					<< Source->TextureUniformIndex << TEXTVIEW("Sampler, ") << SharedSampler << TEXTVIEW(")");
			}
			Printer << ListSeparator << Printer.Arg(5) << ListSeparator << static_cast<int32>(VTLayerIndex)
				<< ListSeparator << TEXTVIEW("VTUniform_Unpack(") << UniformBuffer << TEXTVIEW(".VTPackedUniform[")
				<< Source->TextureUniformIndex << TEXTVIEW("])");
		}
		// Close the VT sample and its optional post-processing call.
		Printer << EndArgs;
		if (bNeedsProcessSuffix)
		{
			Printer << TEXT(')');
		}
	}

	// Copies sampling policy and analysis results into extern storage.
	void CopyTo(FVirtualTextureSampleExtern& Other) const
	{
		Other.SamplerType = SamplerType;
		Other.SamplerSourceMode = SamplerSourceMode;
		Other.VTLayerIndex = VTLayerIndex;
		Other.OutputPrecision = OutputPrecision;
		Other.bUseAnisoSampler = bUseAnisoSampler;
		Other.bPointSample = bPointSample;
	}
};

} // namespace

// Returns the user type for ordinary asset virtual textures.
MIR::FType GetType()
{
	return MIR::FType::MakeUserType(&GVirtualTextureType);
}

// Returns the runtime VT user type for the requested page-table mode.
MIR::FType GetRuntimeType(bool bAdaptive)
{
	return MIR::FType::MakeUserType(bAdaptive ? &GAdaptiveRuntimeVirtualTextureType : &GRuntimeVirtualTextureType);
}

// Returns the user type for the scene MeshPaint virtual texture.
MIR::FType GetMeshPaintType()
{
	return MIR::FType::MakeUserType(&GMeshPaintVirtualTextureType);
}

// Reports whether a type belongs to this virtual texture module.
bool IsType(MIR::FType Type)
{
	return Type.AsUserType<FVirtualTextureType>() != nullptr;
}

// Reports whether a type is the module's collection handle.
bool IsCollectionType(MIR::FType Type)
{
	return Type.AsUserType() == &GVirtualTextureCollectionType;
}

// Reports whether a value selects a virtual collection member.
bool IsTextureFromCollection(MIR::FValueRef Value)
{
	return Value && Value->Type.AsUserType() == &GIndirectVirtualTextureType;
}

bool IsMeshPaintType(MIR::FType Type)
{
	const FVirtualTextureType* VirtualTextureType = Type.AsUserType<FVirtualTextureType>();
	return VirtualTextureType && VirtualTextureType->Kind == ESourceKind::MeshPaint;
}

// Converts a module-owned user type to its material value type.
EMaterialValueType GetMaterialValueType(MIR::FType Type)
{
	if (IsCollectionType(Type))
	{
		return MCT_TextureCollection;
	}
	if (IsMaterialCacheFieldType(Type))
	{
		return MCT_MaterialCacheField;
	}
	return IsMeshPaintType(Type) ? MCT_TextureMeshPaint : IsType(Type) ? MCT_TextureVirtual : MCT_Unknown;
}

// Returns the material value type exposed by a texture-like object.
EMaterialValueType GetTextureMaterialValueType(const UObject* TextureObject)
{
	if (const UTexture* Texture = Cast<UTexture>(TextureObject))
	{
		return Texture->GetMaterialType();
	}
	return TextureObject && TextureObject->IsA<URuntimeVirtualTexture>() ? MCT_TextureVirtual : MCT_Unknown;
}

// Unwraps a VT source and returns its backing texture uniform.
MIR::FValueRef GetTextureUniformValue(MIR::FValueRef Value)
{
	Value = Value ? Value->GetUnderlyingValue() : nullptr;
	if (Value && Value->AsExternDefinition<FVirtualTextureSourceExtern>())
	{
		return Value->As<MIR::FExtern>()->GetArguments()[0];
	}
	return Value;
}

// Unwraps a VT source while rebuilding any surrounding side effects.
MIR::FValueRef GetTextureUniformValue(FMaterialEmitter& Em, MIR::FValueRef Value)
{
	if (const MIR::FSideEffect* SideEffect = Value ? Value->As<MIR::FSideEffect>() : nullptr)
	{
		return Em.SideEffect(GetTextureUniformValue(Em, SideEffect->PassthroughValue), SideEffect->SideEffectValue);
	}
	return GetTextureUniformValue(Value);
}

// Returns the texture object referenced by a regular or virtual texture value.
static UObject* GetTextureObject(MIR::FValueRef Value)
{
	MIR::FValueRef Uniform = GetTextureUniformValue(Value);
	return Uniform ? Uniform->GetTextureObject() : nullptr;
}

// Adapts direct VT sources to the Texture2D ABI used by custom HLSL.
MIR::FValueRef EmitCustomHLSLTextureInput(FMaterialEmitter& Em, MIR::FValueRef Value)
{
	if (!Value || !IsType(Value->Type))
	{
		return Value;
	}
	if (!Value->GetUnderlyingValue()->AsExternDefinition<FVirtualTextureSourceExtern>())
	{
		return Em.Error(TEXT("Custom HLSL inputs only support virtual textures sampled directly from a texture asset or parameter."));
	}
	return Em.Extern<FVirtualTextureCustomHLSLInputExtern>({}, Value);
}

// Returns the texture-reference index assigned to a regular or virtual texture value.
int32 GetTextureReferenceIndex(const MIR::FModule& Module, const MIR::FValue* Value)
{
	if (const FSourceAnalysis* Analysis = FindSourceAnalysis(Module, Value))
	{
		return Analysis->TextureReferenceIndex;
	}
	UObject* TextureObject = Value ? Value->GetTextureObject() : nullptr;
	return TextureObject ? FMaterialModuleData::Get(Module).FindTextureIndex(TextureObject) : INDEX_NONE;
}

// Emits a texture uniform and wraps it as a typed VT source.
static MIR::FValueRef EmitVirtualTextureSource(FMaterialEmitter& Em, FName Name, UObject* TextureObject, EMaterialSamplerType SamplerType, MIR::FType Type, int32 VTLayerIndex, int32 VTPageTableIndex)
{
	// Validate the compact indices stored by the source extern.
	check(VTLayerIndex >= INT16_MIN && VTLayerIndex <= INT16_MAX);
	check(VTPageTableIndex >= 0 && VTPageTableIndex <= UINT16_MAX);

	// Emit the uniform form supported by the source object's class.
	MIR::FValueRef Uniform = TextureObject->IsA<UTexture>()
		? Em.TextureUniform(Name, CastChecked<UTexture>(TextureObject), Type, SamplerType)
		: Em.UserTypeTextureUniform(Name, TextureObject, Type, SamplerType);
	// Wrap the uniform and seed build-time data for preallocated runtime stacks.
	MIR::FValueRef Source = Em.Extern<FVirtualTextureSourceExtern>({ Type, static_cast<int16>(VTLayerIndex), static_cast<uint16>(VTPageTableIndex), INDEX_NONE }, Uniform);
	if (Source.IsNullOrPoison())
	{
		return Source;
	}
	FSourceAnalysis& Analysis = RegisterSource(Em, Source);
	Analysis.PreknownLayerIndex = VTLayerIndex;
	Analysis.PreknownPageTableIndex = VTPageTableIndex;
	Analysis.PreallocatedSourceKey = VTLayerIndex == INDEX_NONE ? nullptr : TextureObject;
	return Source;
}

// Emits an asset texture as either a regular texture or a VT source for the target platform.
MIR::FValueRef EmitTextureUniform(FMaterialEmitter& Em, FName Name, UTexture* Texture, EMaterialSamplerType SamplerType)
{
	check(Texture);
	if (!UseVirtualTexturing(Em.GetShaderPlatform()))
	{
		return Em.TextureUniform(Name, Texture, MIR::FType::MakeTexture2D(), SamplerType);
	}
	return EmitVirtualTextureSource(Em, Name, Texture, SamplerType, GetType(), INDEX_NONE, 0);
}

// Emits a runtime VT source with its adaptive mode and optional preallocated indices.
MIR::FValueRef EmitRuntimeTextureUniform(FMaterialEmitter& Em, FName Name, URuntimeVirtualTexture* VirtualTexture, EMaterialSamplerType SamplerType, int32 VTLayerIndex, int32 VTPageTableIndex)
{
	check(VirtualTexture);
	check(VTLayerIndex == INDEX_NONE || (VTLayerIndex >= 0 && VTLayerIndex <= UINT8_MAX));
	const bool bAdaptive = VirtualTexture->GetAdaptivePageTable();
	return EmitVirtualTextureSource(Em, Name, VirtualTexture, SamplerType, GetRuntimeType(bAdaptive), VTLayerIndex, VTPageTableIndex);
}

// Emits and registers the scene MeshPaint virtual texture source.
MIR::FValueRef EmitMeshPaintTexture(FMaterialEmitter& Em)
{
	MIR::FValueRef Source = Em.Extern<FMeshPaintTextureExtern>({});
	RegisterSource(Em, Source);
	return Source;
}

} // namespace MaterialToMIR::VirtualTexture

namespace MaterialToMIR::VirtualTexture
{

// Emits a regular collection or wraps a virtual collection in its module extern.
MIR::FValueRef EmitTextureCollection(FMaterialEmitter& Em, FName Name, UTextureCollection* TextureCollection)
{
	if (!TextureCollection || !TextureCollection->IsVirtualCollection())
	{
		return Em.TextureCollection(Name, TextureCollection);
	}

	MIR::FValueRef Uniform = Em.UserTypeTextureCollection(Name, TextureCollection, MIR::FType::MakeUserType(&GVirtualTextureCollectionType));
	return Em.Extern<FVirtualTextureCollectionExtern>({ INDEX_NONE, INDEX_NONE }, Uniform);
}

// Emits a regular collection access or a typed indirect VT source.
MIR::FValueRef EmitTextureFromCollection(FMaterialEmitter& Em, MIR::FValueRef Collection, MIR::FValueRef Index, MIR::FType MemberType)
{
	if (!Collection || !Index)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Em.Check(Collection, Index))
	{
		return ErrorValue;
	}
	if (!GetVirtualCollection(Collection))
	{
		return static_cast<MIR::FEmitter&>(Em).TextureFromCollection(Collection, Index, MemberType);
	}
	if (MIR::FValueRef ErrorValue = Em.CheckFeatureLevelIsAtLeast(ERHIFeatureLevel::SM6))
	{
		return ErrorValue;
	}
	if (MemberType != MIR::FType::MakeTexture2D())
	{
		return Em.Error(TEXT("Virtual texture collection sampling only supports Texture2D members."));
	}
	MIR::FValueRef Source = Em.Extern<FIndirectVirtualTextureExtern>({}, Collection, Em.CastToInt(Index, 1));
	if (Source.IsNullOrPoison())
	{
		return Source;
	}
	RegisterSource(Em, Source);
	return Source;
}

// Emits the element count for a regular or virtual texture collection.
MIR::FValueRef EmitTextureCollectionCount(FMaterialEmitter& Em, MIR::FValueRef Collection)
{
	if (GetVirtualCollection(Collection))
	{
		return Em.Extern<FVirtualTextureCollectionCountExtern>({}, Collection);
	}
	return static_cast<MIR::FEmitter&>(Em).TextureCollectionCount(Collection);
}

MIR::FType GetMaterialCacheFieldType()
{
	return MIR::FType::MakeUserType(&GMaterialCacheFieldType);
}

bool IsMaterialCacheFieldType(MIR::FType Type)
{
	return Type.AsUserType() == &GMaterialCacheFieldType;
}

int32 RegisterMaterialCacheFieldStack(FMaterialEmitter& Em, FName ParameterName)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const FMaterialParameterInfo ParameterInfo = Em.MakeParameterInfo(ParameterName);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	// Reuse the stack of an identical parameter, the uniform expression set dedups the same way in PostBuild
	FTranslationData& Data = Em.ModuleUserData().GetOrSetNew<FTranslationData>();
	const int32 StackIndex = Data.MaterialCacheFieldParameters.IndexOfByKey(ParameterInfo);
	if (StackIndex != INDEX_NONE)
	{
		return StackIndex;
	}

	return Data.MaterialCacheFieldParameters.Add(ParameterInfo);
}

// Reuses or registers a MaterialCache tag layout and returns its stack index.
int32 RegisterMaterialCacheTagStack(FMaterialEmitter& Em, const FMaterialCacheTagLayout& Layout)
{
	FTranslationData& Data = Em.ModuleUserData().GetOrSetNew<FTranslationData>();
	// Reuse a stack with the same packed layout identity.
	for (int32 StackIndex = 0; StackIndex < Data.MaterialCacheLayouts.Num(); ++StackIndex)
	{
		if (Data.MaterialCacheLayouts[StackIndex].Guid == Layout.Guid)
		{
			return StackIndex;
		}
	}
	// Append a new layout when no existing stack matches.
	return Data.MaterialCacheLayouts.Add(Layout);
}

// Returns the stable ABuffer user type allocated for one MaterialCache stack.
MIR::FType GetMaterialCacheABufferType(FMaterialEmitter& Em, int32 StackIndex)
{
	// Grow the descriptor table to cover the requested stack.
	FTranslationData& Data = Em.ModuleUserData().GetOrSetNew<FTranslationData>();
	if (Data.MaterialCacheABufferTypes.Num() <= StackIndex)
	{
		Data.MaterialCacheABufferTypes.SetNumZeroed(StackIndex + 1);
	}
	// Allocate the descriptor once in translation-lifetime storage.
	if (!Data.MaterialCacheABufferTypes[StackIndex])
	{
		FMaterialCacheABufferType* Type = Em.ModuleUserData().New<FMaterialCacheABufferType>(StackIndex);
		Data.MaterialCacheABufferTypes[StackIndex] = Type;
	}
	return MIR::FType::MakeUserType(Data.MaterialCacheABufferTypes[StackIndex]);
}

// Emits one physical texture layer from a MaterialCache stack.
MIR::FValueRef EmitMaterialCacheTexture(FMaterialEmitter& Em, int32 StackIndex, int32 LayerIndex)
{
	MIR::FValueRef Source = Em.Extern<FMaterialCacheTextureExtern>({ StackIndex, LayerIndex });
	FSourceAnalysis& Analysis = RegisterSource(Em, Source);
	Analysis.MaterialCacheStackIndex = StackIndex;
	Analysis.MaterialCacheLayerIndex = LayerIndex;
	return Source;
}

// Binds a MaterialCache texture to an optional tag offset and copies its source metadata.
MIR::FValueRef EmitMaterialCacheBinding(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TagOffset)
{
	if (!Texture)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Em.Check(Texture, TagOffset))
	{
		return ErrorValue;
	}
	MIR::FValueRef Source = TagOffset
		? Em.Extern<FMaterialCacheBindingExtern>({ INDEX_NONE, INDEX_NONE }, Texture, TagOffset)
		: Em.Extern<FMaterialCacheBindingExtern>({ INDEX_NONE, INDEX_NONE }, Texture);
	if (Source.IsNullOrPoison())
	{
		return Source;
	}
	const FSourceAnalysis* TextureAnalysis = Em.ModuleUserData().GetOrSetNew<FTranslationData>().Sources.Find(Texture->GetUnderlyingValue());
	check(TextureAnalysis);
	const int32 StackIndex = TextureAnalysis->MaterialCacheStackIndex;
	const int32 LayerIndex = TextureAnalysis->MaterialCacheLayerIndex;
	FSourceAnalysis& Analysis = RegisterSource(Em, Source);
	Analysis.MaterialCacheStackIndex = StackIndex;
	Analysis.MaterialCacheLayerIndex = LayerIndex;
	Analysis.MaterialCacheTagOffset = TagOffset;
	return Source;
}

// Keeps a writer error live so compatibility compiles still report it.
MIR::FValueRef RetainMaterialCacheError(FMaterialEmitter& Em, MIR::FValueRef Value)
{
	if (Em.IsCompatibilityMode() && Value.IsValid() && Value.IsPoison())
	{
		FTranslationData& Data = Em.ModuleUserData().GetOrSetNew<FTranslationData>();
		Data.PendingMaterialCacheErrors.AddUnique(Value.Value);
	}
	return Value;
}

// Records the single deferred ABuffer output written to one MaterialCache stack.
MIR::FValueRef RecordMaterialCacheOutput(FMaterialEmitter& Em, int32 StackIndex, MIR::FValueRef Value, const TCHAR* TagName)
{
	if (Value.IsNullOrPoison())
	{
		return RetainMaterialCacheError(Em, Value);
	}
	const FMaterialCacheABufferType* Type = Value->Type.AsUserType<FMaterialCacheABufferType>();
	check(Type && Type->StackIndex == StackIndex);

	FTranslationData& Data = Em.ModuleUserData().GetOrSetNew<FTranslationData>();
	if (Data.PendingMaterialCacheOutputs.Num() <= StackIndex)
	{
		Data.PendingMaterialCacheOutputs.SetNumZeroed(StackIndex + 1);
	}
	if (Data.PendingMaterialCacheOutputs[StackIndex])
	{
		return RetainMaterialCacheError(Em, Em.Errorf(TEXT("Multiple Material Cache write nodes target tag '%s'. Only one write node per tag is supported."), TagName));
	}
	Data.PendingMaterialCacheOutputs[StackIndex] = Value;
	return {};
}

// Registers MaterialCache layouts and emits deferred custom outputs after graph construction.
void PostBuild(FMaterialEmitter& Em, MIR::FModule& Module)
{
	FMemMark MemMark { FMemStack::Get() };
	const FTranslationData* Data = Module.UserData().Get<FTranslationData>();
	if (!Data)
	{
		return;
	}

	// Register layouts in the same order as their module stack indices.
	FUniformExpressionSet& UniformExpressionSet = FMaterialModuleData::Get(Module).CompilationOutput.UniformExpressionSet;
	for (int32 StackIndex = 0; StackIndex < Data->MaterialCacheLayouts.Num(); ++StackIndex)
	{
		const int32 RegisteredStackIndex = UniformExpressionSet.FindOrAddMaterialCacheTagStack(Data->MaterialCacheLayouts[StackIndex]);
		check(RegisteredStackIndex == StackIndex);
	}

	// Field stacks follow the same emit order
	for (int32 StackIndex = 0; StackIndex < Data->MaterialCacheFieldParameters.Num(); ++StackIndex)
	{
		const int32 RegisteredStackIndex = UniformExpressionSet.FindOrAddMaterialCacheFieldStack(Data->MaterialCacheFieldParameters[StackIndex]);
		check(RegisteredStackIndex == StackIndex);
	}

	if (!Data->PendingMaterialCacheErrors.IsEmpty())
	{
		TArray<MIR::FValueRef, TInlineAllocator<8>> Errors;
		Errors.Reserve(Data->PendingMaterialCacheErrors.Num());
		for (MIR::FValue* Error : Data->PendingMaterialCacheErrors)
		{
			Errors.Add(Error);
		}
		Em.SetCustomOutputs(TEXTVIEW("MaterialCacheErrors"), Errors, EMaterialOutputFrequency::PerPixel);
	}

	// Stop when the material has no MaterialCache write nodes.
	if (Data->PendingMaterialCacheOutputs.IsEmpty())
	{
		return;
	}

	// Keep output indices aligned with tag stack indices, including tags that have no writer.
	TArray<MIR::FValueRef, TInlineAllocator<8>> Outputs;
	Outputs.Reserve(Data->MaterialCacheLayouts.Num());
	for (int32 StackIndex = 0; StackIndex < Data->MaterialCacheLayouts.Num(); ++StackIndex)
	{
		Outputs.Add(Data->PendingMaterialCacheOutputs.IsValidIndex(StackIndex) ? Data->PendingMaterialCacheOutputs[StackIndex] : nullptr);
	}
	Em.SetCustomOutputs(TEXTVIEW("MaterialCache"), Outputs, EMaterialOutputFrequency::PerPixel);
}

bool UsesMaterialCache(const MIR::FModule& Module)
{
	const FTranslationData* Data = Module.UserData().Get<FTranslationData>();
	if (!Data)
	{
		return false;
	}

	// Every Material Cache read and write registers its tag or field stack first.
	return !Data->MaterialCacheLayouts.IsEmpty()
		|| !Data->MaterialCacheFieldParameters.IsEmpty()
		|| !Data->PendingMaterialCacheOutputs.IsEmpty()
		|| !Data->PendingMaterialCacheErrors.IsEmpty();
}

// Summarizes VT stack and feedback counts after MIR analysis.
void PostAnalysis(MIR::FModule& Module)
{
	const FTranslationData* Data = Module.UserData().Get<FTranslationData>();
	if (!Data)
	{
		return;
	}

	// Count stacks that emit feedback requests.
	int32 NumFeedbackRequests = 0;
	for (const FVTStackEntry& Stack : Data->VTStacks)
	{
		NumFeedbackRequests += Stack.bGenerateFeedback ? 1 : 0;
	}
	// Publish feedback and lookup estimates to the material compilation output.
	FMaterialModuleData::Get(Module).CompilationOutput.NumVirtualTextureFeedbackRequests = NumFeedbackRequests;
	FMaterialModuleData::Get(Module).CompilationOutput.EstimatedNumVirtualTextureLookups = Data->VTStacks.Num();
}

// Adds VT and MaterialCache defines required by the generated material shader.
void ModifyCompilationEnvironment(const FMaterial* Material, const MIR::FModule* Module, FShaderCompilerEnvironment& OutEnvironment)
{
	// Publish global counts and feature flags used by the material template.
	const FMaterialCompilationOutput& CompilationOutput = FMaterialModuleData::Get(*Module).CompilationOutput;
	const TConstArrayView<FMaterialVirtualTextureStack> UniformStacks = CompilationOutput.UniformExpressionSet.GetVTStacks();
	OutEnvironment.SetDefine(TEXT("NUM_VIRTUALTEXTURE_SAMPLES"), UniformStacks.Num());
	OutEnvironment.SetDefine(TEXT("NUM_VIRTUALTEXTURE_FEEDBACK_REQUESTS"), CompilationOutput.NumVirtualTextureFeedbackRequests);
	OutEnvironment.SetDefine(TEXT("MATERIAL_VIRTUALTEXTURE_FEEDBACK"), CompilationOutput.NumVirtualTextureFeedbackRequests > 0);
	OutEnvironment.SetDefine(TEXT("VIRTUAL_TEXTURE_OUTPUT"), CompilationOutput.bHasRuntimeVirtualTextureOutputNode != 0);
	OutEnvironment.SetDefine(TEXT("MATERIAL_SAMPLES_CACHE"), Material->SamplesMaterialCache() || Material->IsDefaultMaterial());

	// Stop when this translation produced no module-owned VT state.
	const FTranslationData* Data = Module->UserData().Get<FTranslationData>();
	if (!Data)
	{
		return;
	}

	// Define the page-table bindings required by each allocated stack.
	check(Data->VTStacks.Num() == UniformStacks.Num());
	for (const FVTStackEntry& Stack : Data->VTStacks)
	{
		const int32 StackIndex = Stack.UniformExpressionStackIndex;
		check(UniformStacks.IsValidIndex(StackIndex));
		const FMaterialVirtualTextureStack& UniformStack = UniformStacks[StackIndex];
		switch (Stack.Kind)
		{
			case ESourceKind::Texture:
			case ESourceKind::RuntimeTexture:
			case ESourceKind::AdaptiveRuntimeTexture:
			{
				const bool bAdaptive = Stack.Kind == ESourceKind::AdaptiveRuntimeTexture;
				const MIR::EStage UniformStage = (UniformStack.ShaderFrequencyMask & (1u << SF_Vertex))
					? MIR::Stage_Vertex
					: MIR::Stage_Pixel;
				const TCHAR* UniformBuffer = GetMaterialUniformBufferName(UniformStage);

				// Assemble the regular or runtime VT page-table resources.
				FString PageTableValue = FString::Printf(TEXT("%s.VirtualTexturePageTable0_%d"), UniformBuffer, StackIndex);
				if (UniformStack.GetNumLayers() > 4u)
				{
					PageTableValue += FString::Printf(TEXT(", %s.VirtualTexturePageTable1_%d"), UniformBuffer, StackIndex);
				}
				if (bAdaptive)
				{
					PageTableValue += FString::Printf(TEXT(", %s.VirtualTexturePageTableIndirection_%d"), UniformBuffer, StackIndex);
				}
				OutEnvironment.SetDefine(*FString::Printf(TEXT("VIRTUALTEXTURE_PAGETABLE_%d"), StackIndex), *PageTableValue);
				OutEnvironment.SetDefine(*FString::Printf(TEXT("VIRTUALTEXTURE_PAGETABLE_UNIFORM_%d"), StackIndex), *FString::Printf(TEXT("%s.VTPackedPageTableUniform[%d*2], %s.VTPackedPageTableUniform[%d*2+1]"), UniformBuffer, StackIndex, UniformBuffer, StackIndex));
				break;
			}
			case ESourceKind::MeshPaint:
				// Bind the scene MeshPaint page table and primitive descriptor.
				OutEnvironment.SetDefine(*FString::Printf(TEXT("VIRTUALTEXTURE_PAGETABLE_%d"), StackIndex), TEXT("Scene.MeshPaint.PageTableTexture"));
				OutEnvironment.SetDefine(*FString::Printf(TEXT("VIRTUALTEXTURE_PAGETABLE_UNIFORM_%d"), StackIndex), TEXT("GetMeshPaintTextureDescriptor(GetPrimitiveData(Parameters))"));
				break;
			case ESourceKind::IndirectCollection:
			case ESourceKind::MaterialCache:
				break;
		}
	}
}

// Resolves the requested sampler type and promotes it to a VT sampler.
static EMaterialSamplerType GetVirtualSamplerType(const FMaterialEmitter& Em, MIR::FValueRef Texture, EMaterialSamplerType SamplerType)
{
	// Infer an unspecified sampler type from the one the backing texture uniform was declared with.
	if (SamplerType == SAMPLERTYPE_MAX)
	{
		SamplerType = Em.GetTextureSamplerType(Texture);
	}
	if (SamplerType == SAMPLERTYPE_MAX)
	{
		SamplerType = SAMPLERTYPE_Color;
	}
	// Convert the resolved type to its VT sampling form.
	return PromoteSamplerType(SamplerType);
}

// Converts texture coordinates to the float or addressed LWC form expected by VT sampling.
static void ConvertVirtualTextureCoordinates(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef& TexCoord, ESamplerSourceMode SamplerSourceMode)
{
	// Cast ordinary coordinates directly to float2.
	if (!TexCoord->Type.GetPrimitive().IsDouble())
	{
		TexCoord = Em.CastToFloat(TexCoord, 2);
		return;
	}

	// Resolve and apply address modes before converting LWC coordinates for sampling.
	TextureAddress AddressX = TA_Wrap;
	TextureAddress AddressY = TA_Wrap;
	TextureAddress AddressZ = TA_Wrap;
	UE::MaterialTranslatorUtils::GetTextureAddressForSamplerSource(Cast<UTexture>(GetTextureObject(Texture)), SamplerSourceMode, AddressX, AddressY, AddressZ);
	TexCoord = Em.Cast(TexCoord, MIR::FType::MakeDoubleVector(2));
	if (TexCoord.IsNotPoison())
	{
		TexCoord = Em.ApplyTextureAddressMode(TexCoord, AddressX, AddressY, AddressZ);
	}
}

// Emits the page-table lookup that maps virtual coordinates to a physical texture location.
static MIR::FValueRef EmitPageTable(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef TexCoordDdx, MIR::FValueRef TexCoordDdy, MIR::FValueRef MipValue, ETextureMipValueMode MipValueMode, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	// Resolve texture addressing from the selected sampler source.
	TextureAddress AddressX = TA_Wrap;
	TextureAddress AddressY = TA_Wrap;
	TextureAddress AddressZ = TA_Wrap;
	UTexture* TextureObject = Cast<UTexture>(GetTextureObject(Texture));
	UE::MaterialTranslatorUtils::GetTextureAddressForSamplerSource(TextureObject, Attributes.SamplerSourceMode, AddressX, AddressY, AddressZ);

	// Derive the source aspect ratio when a texture asset is available.
	float AspectRatio = 1.0f;
	if (TextureObject)
	{
		const int32 SizeX = TextureObject->Source.GetSizeX();
		const int32 SizeY = TextureObject->Source.GetSizeY();
		if (SizeX > 0 && SizeY > 0)
		{
			AspectRatio = static_cast<float>(SizeX) / static_cast<float>(SizeY);
		}
	}

	// Replace absent optional inputs with typed zero values for the extern ABI.
	const bool bHasDerivatives = TexCoordDdx && TexCoordDdy;
	const bool bHasMipValue = MipValue.IsValid();
	if (!TexCoordDdx)
	{
		TexCoordDdx = Em.ConstantZero(MIR::FType::MakeFloatVector(2));
		TexCoordDdy = TexCoordDdx;
	}
	if (!MipValue)
	{
		MipValue = Em.ConstantZero(MIR::EScalarKind::Float);
	}

	// Select adaptive lookup behavior from the authoritative source type.
	const FVirtualTextureType* VirtualTextureType = Texture->Type.AsUserType<FVirtualTextureType>();
	check(VirtualTextureType);
	const bool bAdaptive = VirtualTextureType->Kind == ESourceKind::AdaptiveRuntimeTexture;
	return Em.Extern<FVTPageTableExtern>({ AddressX, AddressY, MipValueMode, AspectRatio, INDEX_NONE, INDEX_NONE, bEnableFeedback, bHasDerivatives, bHasMipValue, bAdaptive, }, Texture, TexCoord, TexCoordDdx, TexCoordDdy, MipValue);
}

// Emits a complete VT read by pairing a page-table lookup with a physical texture sample.
static MIR::FValueRef EmitVirtualRead(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef TexCoordDdx, MIR::FValueRef TexCoordDdy, MIR::FValueRef MipValue, ETextureMipValueMode MipValueMode, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	// Emit the page-table lookup before normalizing the sample operands.
	MIR::FValueRef PageTable = EmitPageTable(Em, Texture, TexCoord, TexCoordDdx, TexCoordDdy, MipValue, MipValueMode, Attributes, bEnableFeedback);

	// Fill absent derivatives and mip values for the fixed sample extern ABI.
	if (!TexCoordDdx)
	{
		TexCoordDdx = Em.ConstantZero(MIR::FType::MakeFloatVector(2));
		TexCoordDdy = TexCoordDdx;
	}
	if (!MipValue)
	{
		MipValue = Em.ConstantZero(MIR::EScalarKind::Float);
	}

	// Resolve sampler processing and output precision from the source texture.
	const EMaterialSamplerType SamplerType = GetVirtualSamplerType(Em, Texture, Attributes.SamplerType);
	const MIR::EExternOutputPrecision OutputPrecision = IsLDRSamplerType(SamplerType) && !IsHDRTexture(GetTextureObject(Texture))
		? MIR::EExternOutputPrecision::Half
		: MIR::EExternOutputPrecision::Full;
	// Emit the physical sample and preserve the requested MIR precision flags.
	MIR::FValueRef Result = Em.Extern<FVirtualTextureSampleExtern>({ SamplerType, Attributes.SamplerSourceMode, INDEX_NONE, OutputPrecision, VirtualTextureScalability::IsAnisotropicFilteringEnabled() && MipValueMode != TMVM_MipLevel, Attributes.bPointSample, }, Texture, TexCoord, MipValue, TexCoordDdx, TexCoordDdy, PageTable);
	if (Result.IsNotPoison())
	{
		Result->PrecisionFlags |= Attributes.Precision;
	}
	return Result;
}

static MIR::FValueRef ValidateTextureSampleSource(FMaterialEmitter& Em, MIR::FValueRef Texture, ESamplerSourceMode SamplerSource)
{
	const MIR::FValue* Source = Texture->GetUnderlyingValue();
	if (SamplerSource == SSM_FromTextureAsset && (Source->AsExternDefinition<FMeshPaintTextureExtern>() || Source->AsExternDefinition<FIndirectVirtualTextureExtern>()))
	{
		return Em.Error(TEXT("Texture samples sourced from an extern or collection-derived value have no per-asset sampler companion. Use a shared sampler source (Wrap_WorldGroupSettings / Clamp_WorldGroupSettings / TerrainWeightmapGroupSettings) instead."));
	}
	return {};
}

// Emits the VT fallback used for gather requests.
MIR::FValueRef EmitTextureGather(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::ETextureReadMode GatherMode, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Em.Check(Texture, TexCoord))
	{
		return ErrorValue;
	}
	if (MIR::FValueRef ErrorValue = ValidateTextureSampleSource(Em, Texture, Attributes.SamplerSourceMode))
	{
		return ErrorValue;
	}
	check(IsType(Texture->Type));
	ConvertVirtualTextureCoordinates(Em, Texture, TexCoord, Attributes.SamplerSourceMode);
	if (TexCoord.IsNullOrPoison())
	{
		return TexCoord;
	}
	// Emit an implicit-mip VT read.
	return EmitVirtualRead(Em, Texture, TexCoord, {}, {}, {}, TMVM_None, Attributes, bEnableFeedback);
}

// Emits an implicit VT sample with stage-specific derivative and mip behavior.
MIR::FValueRef EmitTextureSample(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Em.Check(Texture, TexCoord))
	{
		return ErrorValue;
	}
	if (MIR::FValueRef ErrorValue = ValidateTextureSampleSource(Em, Texture, Attributes.SamplerSourceMode))
	{
		return ErrorValue;
	}
	check(IsType(Texture->Type));
	ConvertVirtualTextureCoordinates(Em, Texture, TexCoord, Attributes.SamplerSourceMode);
	if (TexCoord.IsNullOrPoison())
	{
		return TexCoord;
	}

	// Derive analytical gradients when the coordinate graph supports them.
	MIR::FValueRef Ddx = Em.CastToFloatKind(Em.TryAnalyticalPartialDerivative(TexCoord, MIR::EDerivativeAxis::X));
	MIR::FValueRef Ddy = Ddx.IsValid() ? Em.CastToFloatKind(Em.TryAnalyticalPartialDerivative(TexCoord, MIR::EDerivativeAxis::Y)) : MIR::FValueRef{};
	const bool bHasAnalyticDerivatives = Ddy.IsValid();
	// Apply automatic view mip bias directly to available gradients.
	MIR::FValueRef MipBias = bAutomaticViewMipBias ? Em.Builtin(MIR::EBuiltin::TextureMipBias) : MIR::FValueRef{};
	if (bHasAnalyticDerivatives && MipBias)
	{
		const MIR::FValueRef BiasScale = Em.Exponential2(MipBias);
		Ddx = Em.Multiply(Ddx, BiasScale);
		Ddy = Em.Multiply(Ddy, BiasScale);
	}

	// Emit the mip policy supported by each shader stage.
	MIR::FValueRef Vertex = EmitVirtualRead(Em, Texture, TexCoord, {}, {}, Em.ConstantZero(MIR::EScalarKind::Float), TMVM_MipLevel, Attributes, bEnableFeedback);
	MIR::FValueRef Pixel = EmitVirtualRead(Em, Texture, TexCoord, {}, {}, MipBias, bAutomaticViewMipBias ? TMVM_MipBias : TMVM_None, Attributes, bEnableFeedback);
	MIR::FValueRef Compute = EmitVirtualRead(Em, Texture, TexCoord, bHasAnalyticDerivatives ? Ddx : MIR::FValueRef{}, bHasAnalyticDerivatives ? Ddy : MIR::FValueRef{}, bHasAnalyticDerivatives ? MIR::FValueRef{} : MipBias, bHasAnalyticDerivatives ? TMVM_Derivative : bAutomaticViewMipBias ? TMVM_MipBias : TMVM_None, Attributes, bEnableFeedback);
	return Em.StageSwitch(MIR::FType::MakeFloatVector(4), Vertex, Pixel, Compute);
}

// Emits a VT sample at an explicit mip level.
MIR::FValueRef EmitTextureSampleLevel(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipLevel, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord || !MipLevel)
	{
		return {};
	}

	MipLevel = Em.CastToFloatKind(MipLevel);

	if (MIR::FValueRef ErrorValue = Em.Check(Texture, TexCoord, MipLevel))
	{
		return ErrorValue;
	}
	check(IsType(Texture->Type));
	ConvertVirtualTextureCoordinates(Em, Texture, TexCoord, Attributes.SamplerSourceMode);
	if (TexCoord.IsNullOrPoison())
	{
		return TexCoord;
	}

	// Add view bias only to stages where it is valid.
	MIR::FValueRef PixelMipLevel = bAutomaticViewMipBias
		? Em.Add(MipLevel, Em.Builtin(MIR::EBuiltin::TextureMipBias))
		: MipLevel;
	MIR::FValueRef Pixel = EmitVirtualRead(Em, Texture, TexCoord, {}, {}, PixelMipLevel, TMVM_MipLevel, Attributes, bEnableFeedback);
	if (!bAutomaticViewMipBias)
	{
		return Pixel;
	}
	// Keep the original level for vertex sampling and select by stage.
	MIR::FValueRef Vertex = EmitVirtualRead(Em, Texture, TexCoord, {}, {}, MipLevel, TMVM_MipLevel, Attributes, bEnableFeedback);
	return Em.StageSwitch(MIR::FType::MakeFloatVector(4), Vertex, Pixel, Pixel);
}

// Emits a VT sample with an explicit mip bias.
MIR::FValueRef EmitTextureSampleBias(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipBias, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord || !MipBias)
	{
		return {};
	}

	MipBias = Em.CastToFloatKind(MipBias);

	if (MIR::FValueRef ErrorValue = Em.Check(Texture, TexCoord, MipBias))
	{
		return ErrorValue;
	}
	check(IsType(Texture->Type));
	ConvertVirtualTextureCoordinates(Em, Texture, TexCoord, Attributes.SamplerSourceMode);
	if (TexCoord.IsNullOrPoison())
	{
		return TexCoord;
	}
	// Combine the explicit bias with the automatic view bias.
	if (bAutomaticViewMipBias)
	{
		MipBias = Em.Add(MipBias, Em.Builtin(MIR::EBuiltin::TextureMipBias));
	}

	// Convert the bias into gradient scale when analytical derivatives exist.
	MIR::FValueRef Ddx = Em.CastToFloatKind(Em.TryAnalyticalPartialDerivative(TexCoord, MIR::EDerivativeAxis::X));
	MIR::FValueRef Ddy = Ddx.IsValid() ? Em.CastToFloatKind(Em.TryAnalyticalPartialDerivative(TexCoord, MIR::EDerivativeAxis::Y)) : MIR::FValueRef{};
	const bool bHasAnalyticDerivatives = Ddy.IsValid();
	if (bHasAnalyticDerivatives)
	{
		const MIR::FValueRef BiasScale = Em.Exponential2(MipBias);
		Ddx = Em.Multiply(Ddx, BiasScale);
		Ddy = Em.Multiply(Ddy, BiasScale);
	}

	// Emit valid pixel and compute reads and reject vertex-stage bias sampling.
	MIR::FValueRef Pixel = EmitVirtualRead(Em, Texture, TexCoord, {}, {}, MipBias, TMVM_MipBias, Attributes, bEnableFeedback);
	MIR::FValueRef Compute = EmitVirtualRead(Em, Texture, TexCoord, bHasAnalyticDerivatives ? Ddx : MIR::FValueRef{}, bHasAnalyticDerivatives ? Ddy : MIR::FValueRef{}, bHasAnalyticDerivatives ? MIR::FValueRef{} : MipBias, bHasAnalyticDerivatives ? TMVM_Derivative : TMVM_MipBias, Attributes, bEnableFeedback);
	MIR::FValueRef Vertex = Em.AnalysisError(MIR::FType::MakeFloatVector(4), TEXTVIEW("TextureSampleMipBias is only supported in the pixel shader"));
	return Em.StageSwitch(MIR::FType::MakeFloatVector(4), Vertex, Pixel, Compute);
}

// Emits a VT sample with explicit coordinate gradients.
MIR::FValueRef EmitTextureSampleGrad(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef TexCoordDdx, MIR::FValueRef TexCoordDdy, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord || !TexCoordDdx || !TexCoordDdy)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Em.Check(Texture, TexCoord, TexCoordDdx, TexCoordDdy))
	{
		return ErrorValue;
	}
	check(IsType(Texture->Type));
	ConvertVirtualTextureCoordinates(Em, Texture, TexCoord, Attributes.SamplerSourceMode);
	if (TexCoord.IsNullOrPoison())
	{
		return TexCoord;
	}
	// Scale explicit gradients when automatic view mip bias is enabled.
	if (bAutomaticViewMipBias)
	{
		const MIR::FValueRef Scale = Em.Builtin(MIR::EBuiltin::TextureDerivativeMultiply);
		TexCoordDdx = Em.Multiply(TexCoordDdx, Scale);
		TexCoordDdy = Em.Multiply(TexCoordDdy, Scale);
	}

	// Use explicit gradients outside the vertex stage and level zero in the vertex stage.
	MIR::FValueRef Sample = EmitVirtualRead(Em, Texture, TexCoord, TexCoordDdx, TexCoordDdy, {}, TMVM_Derivative, Attributes, bEnableFeedback);
	MIR::FValueRef Vertex = EmitVirtualRead(Em, Texture, TexCoord, {}, {}, Em.ConstantZero(MIR::EScalarKind::Float), TMVM_MipLevel, Attributes, bEnableFeedback);
	return Em.StageSwitch(MIR::FType::MakeFloatVector(4), Vertex, Sample, Sample);
}

// Builds the component swizzle for an attribute stored in a packed layer.
static FString GetMaterialCacheAttributeSwizzleString(const FMaterialCacheLayer& Layer, int32 AttributeIndex, bool bIsStore)
{
	// Resolve the first component and the stored component count.
	uint8 Offset         = GetMaterialCacheLayerAttributeSwizzleOffset(Layer, AttributeIndex, bIsStore);
	uint8 ComponentCount = GetMaterialCacheLayerAttributeComponentCount(Layer, AttributeIndex, bIsStore);

	// Append one swizzle character for each stored component.
	FString Swizzle;
	for (uint8 i = 0; i < ComponentCount; i++)
	{
		switch (Offset++)
		{
		default:
			checkf(false, TEXT("Invalid offset"));
			return Swizzle;
		case 0:
			Swizzle += TEXT("x");
			break;
		case 1:
			Swizzle += TEXT("y");
			break;
		case 2:
			Swizzle += TEXT("z");
			break;
		case 3:
			Swizzle += TEXT("w");
			break;
		}
	}

	return Swizzle;
}

// Returns the normal decode operation selected by a MaterialCache layer.
static EMaterialCacheAttributeDecode GetNormalDecodeOp(FMaterialCacheLayer const& Layer)
{
	return Layer.bWorldSpaceNormals ? EMaterialCacheAttributeDecode::WorldSpaceNormal : EMaterialCacheAttributeDecode::TangentSpaceNormal;
}

// Builds a description of one attribute slice in a packed MaterialCache layer.
static FMaterialCacheAttributeDecode MakeAttributeSlice(const int32 LayerIndex, const int32 Offset, const int32 Count, EMaterialCacheAttributeDecode Op = EMaterialCacheAttributeDecode::None)
{
	FMaterialCacheAttributeDecode Decode;
	Decode.LayerIndex = LayerIndex;
	Decode.SwizzleOffset = Offset;
	Decode.StoredComponentCount = Count;
	Decode.Op = Op;
	return Decode;
}

// Finds the packed layer, component range, and decode operation for an attribute.
FMaterialCacheAttributeDecode GetMaterialCacheAttributeDecode(const FMaterialCacheTagLayout& Layout, int32 PackedAttributeIndex)
{
	if (PackedAttributeIndex < 0)
	{
		return {};
	}

	// Walk the packed index down through the layers until it lands inside one
	int32 AttributeIndex = PackedAttributeIndex;

	for (int32 LayerIndex = 0; LayerIndex < Layout.Layers.Num(); ++LayerIndex)
	{
		FMaterialCacheLayer const& Layer = Layout.Layers[LayerIndex];
		if (AttributeIndex >= Layer.Attributes.Num())
		{
			AttributeIndex -= Layer.Attributes.Num();
			continue;
		}

		const EMaterialCacheAttribute Attribute = Layer.Attributes[AttributeIndex].Attribute;

		// Decode a YCoCg layer as one packed base-color value.
		if (Layer.bYCoCg)
		{
			check(Layer.Attributes.Num() == 1);
			return MakeAttributeSlice(LayerIndex, 0, 0, EMaterialCacheAttributeDecode::BaseColorYCoCg);
		}

		// Resolve component placement directly for layers without a fixed identity.
		if (Layer.Identity == EMaterialCacheAttributeIdentity::None)
		{
			const int32 Offset = GetMaterialCacheLayerAttributeSwizzleOffset(Layer, AttributeIndex, /* bIsStore */ true);
			const int32 Count  = GetMaterialCacheLayerAttributeComponentCount(Layer, AttributeIndex, /* bIsStore */ true);
			return MakeAttributeSlice(LayerIndex, Offset, Count, Attribute == EMaterialCacheAttribute::Normal ? GetNormalDecodeOp(Layer) : EMaterialCacheAttributeDecode::None);
		}

		// Map fixed layer identities to their known component ranges.
		switch (Layer.Identity)
		{
			default:
			{
				checkNoEntry();
				break;
			}
			case EMaterialCacheAttributeIdentity::BaseColorRoughness:
			{
				if (Attribute == EMaterialCacheAttribute::BaseColor)
				{
					return MakeAttributeSlice(LayerIndex, 0, 3);
				}
				if (Attribute == EMaterialCacheAttribute::Roughness)
				{
					return MakeAttributeSlice(LayerIndex, 3, 1);
				}
				break;
			}
			case EMaterialCacheAttributeIdentity::NormalSpecularOpacity:
			{
				if (Attribute == EMaterialCacheAttribute::Normal)
				{
					return MakeAttributeSlice(LayerIndex, 0, 2, GetNormalDecodeOp(Layer));
				}
				if (Attribute == EMaterialCacheAttribute::Specular)
				{
					return MakeAttributeSlice(LayerIndex, 2, 1);
				}
				if (Attribute == EMaterialCacheAttribute::Opacity)
				{
					return MakeAttributeSlice(LayerIndex, 3, 1);
				}
				break;
			}
			case EMaterialCacheAttributeIdentity::SpecularRoughnessMetallicOpacity:
			{
				if (Attribute == EMaterialCacheAttribute::Specular)
				{
					return MakeAttributeSlice(LayerIndex, 0, 1);
				}
				if (Attribute == EMaterialCacheAttribute::Roughness)
				{
					return MakeAttributeSlice(LayerIndex, 1, 1);
				}
				if (Attribute == EMaterialCacheAttribute::Metallic)
				{
					return MakeAttributeSlice(LayerIndex, 2, 1);
				}
				if (Attribute == EMaterialCacheAttribute::Opacity)
				{
					return MakeAttributeSlice(LayerIndex, 3, 1);
				}
				break;
			}
			case EMaterialCacheAttributeIdentity::MetallicWorldPositionOffset:
			{
				if (Attribute == EMaterialCacheAttribute::Metallic)
				{
					return MakeAttributeSlice(LayerIndex, 0, 1);
				}
				if (Attribute == EMaterialCacheAttribute::WorldPosition)
				{
					return MakeAttributeSlice(LayerIndex, 1, 3);
				}
				break;
			}
			case EMaterialCacheAttributeIdentity::RoughnessMetallic:
			{
				if (Attribute == EMaterialCacheAttribute::Roughness)
				{
					return MakeAttributeSlice(LayerIndex, 0, 1);
				}
				if (Attribute == EMaterialCacheAttribute::Metallic)
				{
					return MakeAttributeSlice(LayerIndex, 1, 1);
				}
				break;
			}
			case EMaterialCacheAttributeIdentity::Displacement:
			{
				if (Attribute == EMaterialCacheAttribute::Displacement)
				{
					return MakeAttributeSlice(LayerIndex, 0, 1);
				}
				break;
			}
		}

		// Reject identity mappings that disagree with the packed layer contents.
		checkNoEntry();
		return {};
	}

	return {};
}

// Generates the MaterialCache types and helper functions inserted into the material template.
void GenerateHLSL(const FMaterial* Material, const MIR::FModule* Module, TMap<FString, FString>& OutParameters)
{
	// Initialize the three material-template sections produced by this module.
	FString GeneratedTypes;
	FString GeneratedCommon;
	FString GeneratedPass;

	// Publish empty sections when the material does not use MaterialCache.
	if (!Material->SamplesMaterialCache() && !Material->IsDefaultMaterial())
	{
		OutParameters.Add(TEXT("material_cache_types"),  GeneratedTypes);
		OutParameters.Add(TEXT("material_cache_common"), GeneratedCommon);
		OutParameters.Add(TEXT("material_cache_pass"),   GeneratedPass);
		return;
	}

	// Read the tag-stack layouts recorded while emitting the MIR graph.
	const FTranslationData* Data = Module->UserData().Get<FTranslationData>();

	// Build the default layout when the material has no registered MaterialCache stack.
	TArray<FMaterialCacheTagLayout> DefaultStorage;
	TConstArrayView<FMaterialCacheTagLayout> Layouts;
	if (Data && Data->MaterialCacheLayouts.Num() > 0)
	{
		Layouts = Data->MaterialCacheLayouts;
	}
	else
	{
		FMaterialCacheTagLayout& DefaultLayout = DefaultStorage.AddDefaulted_GetRef();
		PackMaterialCacheAttributeLayers(DefaultMaterialCacheAttributes, DefaultLayout.Layers);
		Layouts = DefaultStorage;
	}

	// Generate one unique set of types and helpers for each tag-stack index.
	for (int32 StackIndex = 0; StackIndex < Layouts.Num(); ++StackIndex)
	{
		const FMaterialCacheTagLayout& Tag = Layouts[StackIndex];

		// Build the numeric suffix shared by this stack's generated symbols.
		FString Postfix = FString::Printf(TEXT("%d"), StackIndex);

		// Emit the ABuffer structure that stores flattened material attributes.
		{
			GeneratedTypes += FString::Printf(TEXT("struct FMaterialCacheABuffer_%s\n"), *Postfix);
			GeneratedTypes += TEXT("{\n");

			GeneratedTypes += TEXT("\tfloat Weight;\n");
			GeneratedTypes += TEXT("\tbool Clipped;\n");
			GeneratedTypes += TEXT("\tfloat3 GeometricNormal;\n");

			// Assign field suffixes in flattened declaration order.
			uint32 LocalCounter = 0;

			// Declare one field per attribute instead of exposing packed layers.
			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				for (const FMaterialCacheAttributeDecl& Declaration : Layer.Attributes)
				{
					const EMaterialCacheAttribute Attribute = Declaration.Attribute;

					GeneratedTypes += FString::Printf(TEXT("\tfloat%u %s;\n"), GetMaterialCacheAttributeComponentCount(Attribute, false), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++));
				}
			}

			GeneratedTypes += TEXT("};\n\n");
		}

		// Emit a helper that constructs the default ABuffer value.
		{
			GeneratedCommon += FString::Printf(TEXT("FMaterialCacheABuffer_%s DefaultMaterialCacheABuffer_%s()\n"), *Postfix, *Postfix);
			GeneratedCommon += TEXT("{\n");
			GeneratedCommon += FString::Printf(TEXT("\tFMaterialCacheABuffer_%s ABuffer = (FMaterialCacheABuffer_%s)0;\n"), *Postfix, *Postfix);
			GeneratedCommon += TEXT("\tABuffer.Weight = 1.0f;\n");
			GeneratedCommon += TEXT("\tABuffer.GeometricNormal = float3(0.0f, 0.0f, 1.0f);\n");

			// Follow the same flattened field order as the structure.
			uint32 LocalCounter = 0;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				for (const FMaterialCacheAttributeDecl& Declaration : Layer.Attributes)
				{
					const EMaterialCacheAttribute Attribute = Declaration.Attribute;

					FString DefaultValue;

					if (Attribute == EMaterialCacheAttribute::Normal)
					{
						DefaultValue = TEXT("float3(0, 0, 1)");
					}

					// Keep zero-initialized fields that need no explicit default.
					if (DefaultValue.IsEmpty())
					{
						LocalCounter++;
						continue;
					}

					GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = %s;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++), *DefaultValue);
				}
			}

			GeneratedCommon += TEXT("\treturn ABuffer;\n");
			GeneratedCommon += TEXT("}\n\n");
		}

		// Emit a helper that unpacks physical float4 layers into an ABuffer.
		{
			FString ParameterStack;

			// List layer parameters individually so the translator can retrieve each parameter code.
			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				if (i != 0)
				{
					ParameterStack += TEXT(", ");
				}

				ParameterStack += FString::Printf(TEXT("float4 Layer%i"), i);
			}

			GeneratedCommon += FString::Printf(TEXT("FMaterialCacheABuffer_%s UnpackMaterialCacheABuffer_%s(%s)\n"), *Postfix, *Postfix, *ParameterStack);
			GeneratedCommon += TEXT("{\n");
			GeneratedCommon += FString::Printf(TEXT("\tFMaterialCacheABuffer_%s ABuffer = (FMaterialCacheABuffer_%s)0;\n"), *Postfix, *Postfix);

			// Follow the same flattened field order as the structure.
			uint32 LocalCounter = 0;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				// Decode a YCoCg layer as one packed base-color attribute.
				if (Layer.bYCoCg)
				{
					GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = VirtualTextureUnpackBaseColorYCoCg(Layer%i.xyzw);\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Layer.Attributes[0].Attribute), LocalCounter++), i);

					check(Layer.Attributes.Num() == 1);
					continue;
				}

				// Decode generic layers from their calculated component swizzles.
				if (Layer.Identity == EMaterialCacheAttributeIdentity::None)
				{
					for (int32 AttributeIndex = 0; AttributeIndex < Layer.Attributes.Num(); AttributeIndex++)
					{
						const EMaterialCacheAttribute Attribute = Layer.Attributes[AttributeIndex].Attribute;

						FString Value = FString::Printf(TEXT("Layer%i.%s"), i, *GetMaterialCacheAttributeSwizzleString(Layer, AttributeIndex, true));

						switch (Attribute)
						{
							default:
								break;
							case EMaterialCacheAttribute::Normal:
							{
								if (Layer.bWorldSpaceNormals)
								{
									GeneratedCommon += FString::Printf(TEXT("\tABuffer.GeometricNormal = UnpackMaterialCacheWSGeometricNormal(%s);\n"), *Value);
									Value = FString::Printf(TEXT("normalize(UnpackMaterialCacheWSShadingNormal(%s))"), *Value);
								}
								else
								{
									Value = FString::Printf(TEXT("UnpackMaterialCacheTSNormal(%s)"), *Value);
								}
								break;
							}
						}

						GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = %s;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++), *Value);
					}
				}
				else
				{
					// Decode fixed identities from their known channel layouts.
					switch (Layer.Identity)
					{
						default:
						{
							checkNoEntry();
							break;
						}
						case EMaterialCacheAttributeIdentity::BaseColorRoughness:
						{
							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.xyz;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::BaseColor), LocalCounter++), i);

							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.w;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), LocalCounter++), i);
							break;
						}
						case EMaterialCacheAttributeIdentity::NormalSpecularOpacity:
						{
							const TCHAR* NormalDecodeFormat = TEXT("\tABuffer.{0} = UnpackMaterialCacheTSNormal(Layer{1}.xy);\n");

							GeneratedCommon += FString::Format(NormalDecodeFormat, { *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Normal), LocalCounter++), i });

							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.z;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Specular), LocalCounter++), i);

							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.w;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Opacity), LocalCounter++), i);
							break;
						}
						case EMaterialCacheAttributeIdentity::SpecularRoughnessMetallicOpacity:
						{
							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.x;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Specular), LocalCounter++), i);

							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.y;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), LocalCounter++), i);

							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.z;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), LocalCounter++), i);

							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.w;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Opacity), LocalCounter++), i);
							break;
						}
						case EMaterialCacheAttributeIdentity::MetallicWorldPositionOffset:
						{
							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.x;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), LocalCounter++), i);

							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.yzw;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::WorldPosition), LocalCounter++), i);
							break;
						}
						case EMaterialCacheAttributeIdentity::RoughnessMetallic:
						{
							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.x;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), LocalCounter++), i);

							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.y;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), LocalCounter++), i);
							break;
						}
						case EMaterialCacheAttributeIdentity::Displacement:
						{
							GeneratedCommon += FString::Printf(TEXT("\tABuffer.%s = Layer%i.x;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Displacement), LocalCounter++), i);
							break;
						}
					}
				}
			}

			GeneratedCommon += TEXT("\treturn ABuffer;\n");
			GeneratedCommon += TEXT("}\n\n");
		}

		// Emit the write-path constructor that assigns flattened inputs to ABuffer fields.
		{
			FString ParameterStack;
			FString Assignments;

			uint32 LocalCounter = 0;
			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				for (const FMaterialCacheAttributeDecl& Declaration : Layer.Attributes)
				{
					const EMaterialCacheAttribute Attribute = Declaration.Attribute;

					FString FieldName = FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++);

					if (!ParameterStack.IsEmpty())
					{
						ParameterStack += TEXT(", ");
					}

					ParameterStack += FString::Printf(TEXT("float%u %s"), GetMaterialCacheAttributeComponentCount(Attribute, false), *FieldName);
					Assignments    += FString::Printf(TEXT("\tABuffer.%s = %s;\n"), *FieldName, *FieldName);
				}
			}

			GeneratedCommon += FString::Printf(TEXT("FMaterialCacheABuffer_%s MakeMaterialCacheABuffer_%s(%s)\n"), *Postfix, *Postfix, *ParameterStack);
			GeneratedCommon += TEXT("{\n");
			GeneratedCommon += FString::Printf(TEXT("\tFMaterialCacheABuffer_%s ABuffer = (FMaterialCacheABuffer_%s)0;\n"), *Postfix, *Postfix);
			GeneratedCommon += TEXT("\tABuffer.Weight = 1.0f;\n");
			GeneratedCommon += TEXT("\tABuffer.GeometricNormal = float3(0.0f, 0.0f, 1.0f);\n");
			GeneratedCommon += Assignments;
			GeneratedCommon += TEXT("\treturn ABuffer;\n");
			GeneratedCommon += TEXT("}\n\n");
		}

		// Emit a helper that builds an ABuffer from standard pixel material inputs.
		{
			GeneratedPass += FString::Printf(TEXT("FMaterialCacheABuffer_%s GetABufferFromMaterialInputs_%s(in FPixelMaterialInputs PixelMaterialInputs)\n"), *Postfix, *Postfix);
			GeneratedPass += TEXT("{\n");

			GeneratedPass += FString::Printf(TEXT("\tFMaterialCacheABuffer_%s ABuffer = (FMaterialCacheABuffer_%s)0;\n"), *Postfix, *Postfix);
			GeneratedPass += TEXT("\tABuffer.Weight = 1.0f;\n");

			// Follow the same flattened field order as the structure.
			uint32 LocalCounter = 0;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				for (const FMaterialCacheAttributeDecl& Declaration : Layer.Attributes)
				{
					const EMaterialCacheAttribute Attribute = Declaration.Attribute;

					FString Value;
					switch (Attribute)
					{
						case EMaterialCacheAttribute::BaseColor:
							Value = TEXT("saturate(PixelMaterialInputs.BaseColor)");
							break;
						case EMaterialCacheAttribute::Normal:
							Value = TEXT("normalize(PixelMaterialInputs.Normal)");
							break;
						case EMaterialCacheAttribute::Roughness:
							Value = TEXT("saturate(PixelMaterialInputs.Roughness)");
							break;
						case EMaterialCacheAttribute::Specular:
							Value = TEXT("saturate(PixelMaterialInputs.Specular)");
							break;
						case EMaterialCacheAttribute::Metallic:
							Value = TEXT("saturate(PixelMaterialInputs.Metallic)");
							break;
						case EMaterialCacheAttribute::Displacement:
							Value = TEXT("saturate(PixelMaterialInputs.Displacement)");
							break;
						case EMaterialCacheAttribute::Opacity:
						case EMaterialCacheAttribute::WorldPosition:
						case EMaterialCacheAttribute::WorldHeight:
						case EMaterialCacheAttribute::SurfaceDistance:
						case EMaterialCacheAttribute::Mask:
						case EMaterialCacheAttribute::Float:
							LocalCounter++;
							continue;
					}

					GeneratedPass += FString::Printf(TEXT("\tABuffer.%s = %s;\n"), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++), *Value);
				}
			}

			GeneratedPass += TEXT("\treturn ABuffer;\n");
			GeneratedPass += TEXT("}\n\n");
		}

		// Attributes the cache render derives from the sample rather than the graph
		GeneratedPass += GenerateMaterialCacheDerivedAttributeResolveHLSL(Tag.Layers, Postfix);

		// Emit the cache-pass helper that loads and unpacks all layers at one physical pixel.
		{
			GeneratedPass += FString::Printf(TEXT("FMaterialCacheABuffer_%s LoadMaterialCacheABufferPixel_%s(uint3 PhysicalLocation, uint2 PagePixel)\n"), *Postfix, *Postfix);
			GeneratedPass += TEXT("{\n");
			GeneratedPass += TEXT("\tPhysicalLocation.xy += PagePixel;\n");

			// Build the ordered layer arguments passed to the unpack helper.
			FString ArgumentStack;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				if (i != 0)
				{
					ArgumentStack += TEXT(", ");
				}

				ArgumentStack += FString::Printf(TEXT("MaterialCachePass.RWABuffer_%i[PhysicalLocation]"), i);
			}

			GeneratedPass += FString::Printf(TEXT("\treturn UnpackMaterialCacheABuffer_%s(%s);\n"), *Postfix, *ArgumentStack);
			GeneratedPass += TEXT("}\n\n");
		}

		// Emit the cache-pass helper that packs and stores an ABuffer at one physical pixel.
		{
			GeneratedPass += FString::Printf(TEXT("void StoreMaterialCacheABufferPixel_%s(in FMaterialCacheABuffer_%s ABuffer, uint3 PhysicalLocation, uint2 PagePixel)\n"), *Postfix, *Postfix);
			GeneratedPass += TEXT("{\n");

			GeneratedPass += TEXT("\tPhysicalLocation.xy += PagePixel;\n");

			// Follow the same flattened field order as the structure.
			uint32 LocalCounter = 0;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				GeneratedPass += FString::Printf(TEXT("\tfloat4 Layer%i = 0;\n"), i);

				// Pack generic layers through their calculated component swizzles.
				if (Layer.Identity == EMaterialCacheAttributeIdentity::None)
				{
					for (int32 AttributeIndex = 0; AttributeIndex < Layer.Attributes.Num(); AttributeIndex++)
					{
						const EMaterialCacheAttribute Attribute = Layer.Attributes[AttributeIndex].Attribute;

						FString Value = FString::Printf(TEXT("ABuffer.%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++);

						switch (Attribute)
						{
							default:
								break;
							case EMaterialCacheAttribute::Normal:
							{
								if (Layer.bWorldSpaceNormals)
								{
									Value = FString::Printf(TEXT("PackMaterialCacheWSNormals(ABuffer.GeometricNormal, %s)"), *Value);
								}
								else
								{
									Value = FString::Printf(TEXT("PackMaterialCacheTSNormal(%s)"), *Value);
								}
								break;
							}
						}

						GeneratedPass += FString::Printf(TEXT("\tLayer%u.%s = %s;\n"), i, *GetMaterialCacheAttributeSwizzleString(Layer, AttributeIndex, true), *Value);
					}
				}
				else
				{
					// Pack fixed identities into their known channel layouts.
					switch (Layer.Identity)
					{
						default:
						{
							checkNoEntry();
							break;
						}
						case EMaterialCacheAttributeIdentity::BaseColorRoughness:
						{
							int32 BaseColorIndex = LocalCounter++;
							int32 RoughnessIndex = LocalCounter++;

							GeneratedPass += FString::Printf(TEXT("\tLayer%u = float4(ABuffer.%s, ABuffer.%s);\n"), i, *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::BaseColor), BaseColorIndex), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), RoughnessIndex));
							break;
						}
						case EMaterialCacheAttributeIdentity::NormalSpecularOpacity:
						{
							int32 NormalIndex = LocalCounter++;
							int32 SpecularIndex = LocalCounter++;
							int32 OpacityIndex = LocalCounter++;

							const TCHAR* NormalEncodeFormat = TEXT("\tLayer{0} = float4(PackMaterialCacheTSNormal(ABuffer.{1}), ABuffer.{2}, ABuffer.{3});\n");

							GeneratedPass += FString::Format(NormalEncodeFormat, { i, *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Normal), NormalIndex), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Specular), SpecularIndex), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Opacity), OpacityIndex) });
							break;
						}
						case EMaterialCacheAttributeIdentity::SpecularRoughnessMetallicOpacity:
						{
							int32 SpecularIndex = LocalCounter++;
							int32 RoughnessIndex = LocalCounter++;
							int32 MetallicIndex = LocalCounter++;
							int32 OpacityIndex = LocalCounter++;

							GeneratedPass += FString::Printf(TEXT("\tLayer%u = float4(ABuffer.%s, ABuffer.%s, ABuffer.%s, ABuffer.%s);\n"), i, *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Specular), SpecularIndex), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), RoughnessIndex), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), MetallicIndex), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Opacity), OpacityIndex));
							break;
						}
						case EMaterialCacheAttributeIdentity::MetallicWorldPositionOffset:
						{
							int32 MetallicIndex = LocalCounter++;
							int32 PositionIndex = LocalCounter++;

							GeneratedPass += FString::Printf(TEXT("\tLayer%u = float4(ABuffer.%s, ABuffer.%s);\n"), i, *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), MetallicIndex), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::WorldPosition), PositionIndex));
							break;
						}
						case EMaterialCacheAttributeIdentity::RoughnessMetallic:
						{
							int32 RoughnessIndex = LocalCounter++;
							int32 MetallicIndex = LocalCounter++;

							GeneratedPass += FString::Printf(TEXT("\tLayer%u = float4(ABuffer.%s, ABuffer.%s, 0, 0);\n"), i, *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), RoughnessIndex), *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), MetallicIndex));
							break;
						}
						case EMaterialCacheAttributeIdentity::Displacement:
						{
							int32 DisplacementIndex = LocalCounter++;

							GeneratedPass += FString::Printf(TEXT("\tLayer%u = float4(ABuffer.%s, 0, 0, 0);\n"), i, *FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Displacement), DisplacementIndex));
							break;
						}
					}
				}

				GeneratedPass += FString::Printf(TEXT("\tMaterialCachePass.RWABuffer_%i[PhysicalLocation] = Layer%u;\n"), i, i);
			}

			GeneratedPass += TEXT("}\n\n");
		}

		// Emit the fixed-function helper that interpolates every ABuffer attribute.
		{
			GeneratedPass += FString::Printf(TEXT("FMaterialCacheABuffer_%s BlendMaterialCacheFixedFunctionLerp_%s(in FMaterialCacheABuffer_%s Bottom, in FMaterialCacheABuffer_%s Top, float Weight)\n"), *Postfix, *Postfix, *Postfix, *Postfix);
			GeneratedPass += TEXT("{\n");
			GeneratedPass += FString::Printf(TEXT("\tFMaterialCacheABuffer_%s Out = (FMaterialCacheABuffer_%s)0;\n"), *Postfix, *Postfix);

			// Follow the same flattened field order as the structure.
			uint32 LocalCounter = 0;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				for (const FMaterialCacheAttributeDecl& Declaration : Layer.Attributes)
				{
					const EMaterialCacheAttribute Attribute = Declaration.Attribute;

					FString Name = FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++);

					GeneratedPass += FString::Printf(TEXT("\tOut.%s = lerp(Bottom.%s, Top.%s, Weight);\n"), *Name, *Name, *Name);
				}
			}

			GeneratedPass += TEXT("\tOut.GeometricNormal = normalize(lerp(Bottom.GeometricNormal, Top.GeometricNormal, Weight));\n");
			GeneratedPass += TEXT("\treturn Out;\n");
			GeneratedPass += TEXT("}\n\n");
		}
	}

	// Alias analytic cache outputs to the per-pixel functions emitted by MIR.
	if (Data)
	{
		for (int32 StackIndex = 0; StackIndex < Data->PendingMaterialCacheOutputs.Num(); ++StackIndex)
		{
			if (Data->PendingMaterialCacheOutputs[StackIndex])
			{
				GeneratedCommon += FString::Printf(TEXT("#define GetMaterialCache%d_Analytic GetMaterialCache%d\n"), StackIndex, StackIndex);
			}
		}
	}

	// Publish the generated text under the material template's replacement keys.
	OutParameters.Add(TEXT("material_cache_types"),  GeneratedTypes);
	OutParameters.Add(TEXT("material_cache_common"), GeneratedCommon);
	OutParameters.Add(TEXT("material_cache_pass"),   GeneratedPass);
}

} // namespace MaterialToMIR::VirtualTexture

#endif // WITH_EDITOR
