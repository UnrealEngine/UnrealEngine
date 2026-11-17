// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MIR/MIRValues.h"
#include "Materials/MIR/MIRUserData.h"
#include "MaterialShared.h"
#include "Math/NumericLimits.h"
#include "Misc/MemStack.h"

#if WITH_EDITOR

namespace MIR {

// This class represents the intermediate representation (IR) of a material build.
// The IRModule includes an IR value graph, produced through expression analysis,
// as well as metadata on resource usage and reflection. The IR graph serves as an
// abstract representation of the material and must be translated into a target backend
// such as HLSL or specific Preshader opcodes for execution.
//
// This class is designed to be backend-agnostic, meaning it does not contain any
// HLSL code nor does it configure a MaterialCompilationOutput instance. The data
// stored within this class should be sufficient to enable translation to any supported
// backend without requiring additional processing or validation.
class FModule
{
public:
	// Represents an error encountered during material processing.
	struct FError
	{
		// The material expression from which this error originates.
		UMaterialExpression* Expression;

		// A textual description of the error.
		FString Message;

		// Emitter-assigned diagnostic order; unindexed errors sort last.
		uint32 ReportIndex = MAX_uint32;
	};

	// Stores information about the resources used by the translated material.
	// MIR_TODO: MIR should treat texture coordinates like any other interpolated value.
	// Alternatively, interpolation could live outside MIR because vertex-to-pixel data flow is material-specific.
	// MIR entry points should not require fixed vertex, pixel, or compute semantics.
	struct FStatistics
	{
		// TexCoords used in the pixel/compute stages. The highest set bit defines the interpolated span,
		// and each clear bit identifies a page available to custom vertex interpolators.
		uint32 InterpolatedTexCoordsMask{};

		// Number of texture coordinates used by the material in the vertex stage.
		int32 NumVertexTexCoords{};

		// Total number of user vertex-interpolator scalars used by the material.
		int32 NumUsedVertexInterpolatorScalars{};

		// Estimated number of texture samplers consumed per shader stage.
		int32 EstimatedTextureSamplesVS{};
		int32 EstimatedTextureSamplesPS{};

		// Dynamic particle parameter indices used by this material.
		uint32 DynamicParticleParameterMask{};
	};

	// An entry point is a sequence of instructions that evaluates a set of "output" instructions.
	// A way to think of an entry point is as the "main scope" or the "body" of a C function.
	// Each shader stage (Vertex, Pixel and Compute) gets its own entry point with one or more outputs.
	// Other entry points are crated by user specified "local functions", such as custom outputs.
	struct FEntryPoint
	{
		// This entry point's user name.
		FStringView Name;
		
		// The shader stage this entry point is intended to run in.
		MIR::EStage Stage;
		
		// The root block containing this entry point's instructions.
		MIR::FBlock RootBlock;

		// An array of terminal values this entry point evaluates.
		TArray<MIR::FInstruction*> Outputs;
	};

	// Models a group of custom outputs contained in the module.
	// Custom outputs are user-created and supplement the base outputs in the material (Normal, BaseColor, etc)
	struct FCustomOutputGroup
	{
		// Name of the custom output group, e.g. "TangentOutput".
		FStringView Name;

		// The number of declared output slots in this group, including any that were skipped by the caller.
		int32 NumOutputs;

		// The number of slots actually emitted for this group.
		// May be less than NumOutputs when callers passed empty FValueRefs into FEmitter::SetCustomOutputs to skip slots.
		int32 NumEmittedOutputs;

		// The index in FModule::GetCustomOutputs() of the first output in this group.
		// E.g. the index of "TangentOutput0"
		int32 CustomOutputInstructionsBegin;

		// The group's own entry point, or INDEX_NONE when evaluated in the stage entry point.
		int32 EntryPointIndex = INDEX_NONE;
	};

	// Description of a single custom output registered in the module.
	struct FCustomOutput
	{
		// Name of the individual custom output, e.g. "TangentOutput0".
		FStringView Name;

		// Type of the custom output value.
		MIR::FType Type;

		// Whether this output is evaluated per-vertex or per-pixel.
		MIR::EMaterialOutputFrequency Frequency;

		// The output's own entry point evaluated by its getter, or INDEX_NONE when evaluated in the stage entry point.
		int32 EntryPointIndex = INDEX_NONE;
	};

	// Specific Substrate data that needs to be handled in a specific way today when emitting back shader code from IR.
	struct FSubstrateData
	{
		FString PixelMembersDeclarationHLSL;
		FString PixelInputInitializerValuesHLSL;
		FString TreeHLSL;
	};

public:
	FModule();
	~FModule();

	// Clears the module, releasing all stored data.
	void Empty();

	// Use returned object to Make/Set and then later Get user data that needs bound to a module and with
	// the same lifetime of this module.
	// This mechanism is useful to declare feature-specific sidecar data that you can for instance read/write
	// in support of custom Extern instructions when implementing a new feature. These side effects can be after
	// translation further manipulated to complete your feature implementation.
	FUserData& UserData() { return MyUserData; }
	const FUserData& UserData() const { return MyUserData; }

	// Returns the shader platform associated with this module.
	EShaderPlatform GetShaderPlatform() const { return ShaderPlatform; }

	// Returns the target platform interface associated with this module.
	const ITargetPlatform* GetTargetPlatform() const { return TargetPlatform; };

	// Returns the feature level associated with this module.
	ERHIFeatureLevel::Type GetFeatureLevel() const { return FeatureLevel; }

	// Returns the quality level associated with this module.
	EMaterialQualityLevel::Type GetQualityLevel() const { return QualityLevel; }

	// Returns the blend mode associated with this module.
	EBlendMode GetBlendMode() const { return BlendMode; }

	// Returns the material domain associated with this module.
	EMaterialDomain GetMaterialDomain() const { return MaterialDomain; }

	// Retrieves the material compilation output.
	const FMaterialCompilationOutput& GetCompilationOutput() const { return CompilationOutput; }
	FMaterialCompilationOutput& GetCompilationOutput() { return CompilationOutput; }

	// Access translator only state used in final calculation of material compilation output.
	void SetUsesVertexPosition() { bUsesVertexPosition = 1; }
	bool UsesVertexPosition() const { return bUsesVertexPosition != 0; }
	void SetUsesSceneDepth() { bUsesSceneDepth = 1; }
	bool UsesSceneDepth() const { return bUsesSceneDepth != 0; }
	void SetPotentiallyManipulateTexCoords() { bPotentiallyManipulateTexCoords = 1; }
	bool PotentiallyManipulateTexCoords() const { return bPotentiallyManipulateTexCoords != 0; }
	void SetIsFullyRough() { bIsFullyRough = 1; }
	bool IsFullyRough() const { return bIsFullyRough != 0; }

	// Adds a new entry point with specified name, stage and optionally the expected number of evaluated output values hint.
	int32 AddEntryPoint(FStringView Name, MIR::EStage Stage, int32 NumOutputsHint = 0);

	// Returns the number of procedures inthe module.
	int32 GetNumEntryPoints() const { return EntryPoints.Num(); }

	// Gets the entry point of given Index previously added with AddEntryPoint().
	FEntryPoint& GetEntryPoint(int32 Index) { return EntryPoints[Index]; }
	const FEntryPoint& GetEntryPoint(int32 Index) const { return EntryPoints[Index]; }

	// ADds a value to the module's list of all values.
	void AddValue(MIR::FValue* Value) { Values.Add(Value); }

	// Sets the value of a material property for future reference.
	void SetPropertyValue(EMaterialProperty Property, MIR::FValue* Value) { check(Property < MP_MaterialAttributes); PropertyValues[Property] = Value; }
	
	// Records a custom output.
	void AddCustomOutput(const FCustomOutput& Info) { CustomOutputs.Push(Info); }

	// Returns the array of custom outputs.
	TConstArrayView<FCustomOutput> GetCustomOutputs() const { return CustomOutputs; }

	// Records a new custom output group.
	void BeginCustomOutputGroup(FStringView Name, int32 NumOutputs, int32 NumEmittedOutputs, int32 EntryPointIndex = INDEX_NONE);

	// Returns the array custom output groups.
	TConstArrayView<FCustomOutputGroup> GetCustomOutputGroups() const { return CustomOutputGroups; }

	// Retrieves the value a meterial property is assigned to.
	const MIR::FValue* GetPropertyValue(EMaterialProperty Property) const { return PropertyValues[Property]; }

	// Returns a list of all environment define names this module requires to be enabled for shader compilation. @massimo.tristano refactor this
	const TSet<FName>& GetEnvironmentDefines() const { return EnvironmentDefines; }

	// Adds an environment define.
	void AddEnvironmentDefine(FName Name) { EnvironmentDefines.Add(Name); }

	// Temporary. @massimo.tristano refactor this
	TConstArrayView<TPair<FName, int32>> GetIntegerEnvironmentDefines() const { return IntegerEnvironmentDefines; }

	// Temporary. @massimo.tristano refactor this
	void AddIntegerEnvironmentDefine(FName Name, int32 Value);

	// Provides access to the translated material statistics.
	const FStatistics& GetStatistics() const { return Statistics; }

	// Provides mutable access to the translated material statistics.
	FStatistics& GetStatistics() { return Statistics; }

	// Adds to the per-stage sampler estimate.
	void AddEstimatedTextureSamples(MIR::EStage Stage, int32 Count);

	// Retrieves parameter info for a given parameter ID.
	const FMaterialParameterInfo& GetParameterInfo(uint32 ParameterId) const { return ParameterIdToData[ParameterId].Key; }

	// Retrieves parameter metadata for a given parameter ID.
	const FMaterialParameterMetadata& GetParameterMetadata(uint32 ParameterId) const { return ParameterIdToData[ParameterId].Value; }

	// Find existing or add a material parameter collection -- may return INDEX_NONE if too many have already been added.
	int32 FindOrAddParameterCollection(UMaterialParameterCollection* ParameterCollection);

	// Returns the list of material parameter collections used by this material.
	TConstArrayView<UMaterialParameterCollection*> GetParameterCollections() const { return ParameterCollections; }

	// Adds an HLSL function in the module.
	void AddFunctionHLSL(const MIR::FFunctionHLSL* Function);

	// Returns the array of HLSL-defined user-functions in the module.
	TConstArrayView<const MIR::FFunctionHLSL*> GetFunctionHLSLs() const { return FunctionHLSLs; };

	// Flags a shading model as used by this material.
	void AddShadingModel(EMaterialShadingModel InShadingModel);

	// Returns the shading models used by this material.
	FMaterialShadingModelField GetCompiledShadingModels() const { return this->ShadingModelsFromCompilation; }

	// Returns true if the given property has a non default value.  Similar to FHLSLMaterialTranslator::IsMaterialPropertyUsed.
	bool IsMaterialPropertyUsed(EMaterialProperty InProperty) const;

	// Stores a user-defined string and returns a view of it.
	FStringView InternString(FStringView InString);

	// Returns the tuple type with the given element types, recording it if this is the first request. Equal element lists
	// return the same descriptor, so tuple types compare by address. Elements must be storable and not column vectors.
	const FTupleType* FindOrAddTupleType(TConstArrayView<FType> Elements);

	// Checks if the module is valid (i.e., contains no errors).
	bool IsValid() const { return Errors.IsEmpty(); }

	// Returns a list of errors encountered during processing.
	TArrayView<const FError> GetErrors() const { return Errors; }

	// Reports a translation error.
	void AddError(UMaterialExpression* Source, FString Message, uint32 ReportIndex = MAX_uint32);

	// Orders diagnostics by report index, then by case-sensitive message text.
	void SortErrors();
	
	// Returns the internal memory allocator backing all module-owned allocations.
	FMemStackBase& GetAllocator() { return Allocator; }

	const FSubstrateData& GetSubstrateData() const
	{
		return SubstrateData;
	}

private:
	// The chunk allocator used to contain child allocations (e.g., values, interned strings, etc)
	FMemStackBase Allocator;

	// Sidecar storage for feature-specific data attached to this module (see GetUserData()).
	FUserData MyUserData;

	// Target shader platform.
	EShaderPlatform ShaderPlatform;

	// Target platform interface.
	const ITargetPlatform* TargetPlatform;

	// Target feature level.
	ERHIFeatureLevel::Type FeatureLevel;

	// Target quality level.
	EMaterialQualityLevel::Type QualityLevel;

	// Target blend mode -- separate from UMaterial, as it may potentially overridden in a UMaterialInstance.
	EBlendMode BlendMode;

	// Target material domain -- separate from UMaterial, as derived translations such as material baking override it.
	EMaterialDomain MaterialDomain{};

	// Compilation output data.
	FMaterialCompilationOutput CompilationOutput;

	// Array of all the IR values contained in this module.
	TArray<MIR::FValue*> Values;

	// Array of entry points in this module.
	TArray<FEntryPoint> EntryPoints;

	// The final value assigned to each concrete material property.
	MIR::FValue* PropertyValues[MP_MaterialAttributes];

	// Array of user-generated custom outputs in this module. 
	TArray<FCustomOutput> CustomOutputs;

	// Array of custom output groups in this module.
	TArray<FCustomOutputGroup> CustomOutputGroups;

	// Compilation statistics.
	FStatistics Statistics;

	// Maps parameter info to IDs.
	TMap<FMaterialParameterInfo, uint32> ParameterInfoToId;

	// Parameter metadata.
	TArray<TPair<FMaterialParameterInfo, FMaterialParameterMetadata>> ParameterIdToData;

	// Stores the set of user generated interned strings in this module.
	TSet<FStringView> InternedStrings;

	// Matches tuple descriptors by their element types.
	struct FTupleTypeKeyFuncs : BaseKeyFuncs<const FTupleType*, TConstArrayView<FType>>
	{
		static TConstArrayView<FType> GetSetKey(const FTupleType* TupleType);
		static bool Matches(TConstArrayView<FType> A, TConstArrayView<FType> B);
		static uint32 GetKeyHash(TConstArrayView<FType> Key);
	};

	// The tuple types recorded in this module (see FindOrAddTupleType).
	TSet<const FTupleType*, FTupleTypeKeyFuncs> TupleTypes;

	// Environment define names for shader compilation in this module.
	// @massimo.tristano refactor this into a better way to carry output flags from the builder to the backend.
	TSet<FName> EnvironmentDefines;
	TArray<TPair<FName, int32>> IntegerEnvironmentDefines;

	// Parameter collections referenced by this module.
	TArray<UMaterialParameterCollection*> ParameterCollections;

	// Array of HLSL-defined user-functions in the module.
	TArray<const MIR::FFunctionHLSL*> FunctionHLSLs;

	// Shading models used by this material.
	FMaterialShadingModelField ShadingModelsFromCompilation;

	// Substrate compiled data.
	FSubstrateData SubstrateData;

	// List of compilation errors.
	TArray<FError> Errors;

	// Translator only state used in final calculation of material compilation output.
	uint8 bUsesVertexPosition : 1 = 0;
	uint8 bUsesSceneDepth : 1 = 0;
	uint8 bPotentiallyManipulateTexCoords : 1 = 0;
	uint8 bIsFullyRough : 1 = 0;

	// @massimo.tristano remove these friends and instead add the necessary public facing
	// non-const accessors
	friend FEmitter;
	friend Internal::FModuleBuilder;
	friend Internal::FModuleAnalyzer;
};

} // namespace MIR

#endif // #if WITH_EDITOR
