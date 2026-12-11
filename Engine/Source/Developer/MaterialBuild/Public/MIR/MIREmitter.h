// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "MIR/MIRCommon.h"
#include "MIR/MIRTypes.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRExtern.h"
#include "MIR/MIRUserData.h"
#include "Templates/Function.h"

#if WITH_EDITOR

#define UE_API MATERIALBUILD_API

namespace MIR {

enum class EVectorComponent : uint8_t
{
	X, Y, Z, W, 
};

// Return the lower case string representation of given component (e.g. "x")
UE_API const TCHAR* VectorComponentToString(EVectorComponent);

// This utility data structure is used to define how a swizzle operation should be performed.
struct FSwizzleMask
{
	// Which component should be extracted from the argument, in order. E.g. [Z, Z, X] to model "MyVec.zzx".
	EVectorComponent Components[4];

	// How many components have been defined for swizzle should be made of (maximum four).
	int NumComponents{};
	
	// Convenience ".xy" swizzle mask.
	static FSwizzleMask XY() { return { EVectorComponent::X, EVectorComponent::Y }; }
	
	// Convenience ".zw" swizzle mask.
	static FSwizzleMask ZW() { return { EVectorComponent::Z, EVectorComponent::W }; }

	// Convenience ".xyz" swizzle mask.
	static FSwizzleMask XYZ() { return { EVectorComponent::X, EVectorComponent::Y, EVectorComponent::Z }; }

	FSwizzleMask() {}
	UE_API FSwizzleMask(EVectorComponent X);
	UE_API FSwizzleMask(EVectorComponent X, EVectorComponent Y);
	UE_API FSwizzleMask(EVectorComponent X, EVectorComponent Y, EVectorComponent Z);
	UE_API FSwizzleMask(EVectorComponent X, EVectorComponent Y, EVectorComponent Z, EVectorComponent W);
	UE_API FSwizzleMask(bool bMaskX, bool bMaskY, bool bMaskZ, bool bMaskW);

	// Pushes a component to this swizzle mask.
	UE_API void Append(EVectorComponent Component);

	// Returns true if this is an identity swizzle mask XYZW, which implies i.e. it's a redundant swizzle mask.
	UE_API bool IsXYZW() const;

	const EVectorComponent* begin() const { return Components; }
	const EVectorComponent* end() const { return Components + NumComponents; }
};

// A lightweight wrapper around FValue* that also optionally tracks the frontend input it was read from.
// Used to carry both value and its origin in the source graph.
// A null reference has its FValue* set to nullptr and evaluates false. An invalid reference
// is either null or holds FInvalid.
// Emitter APIs accept null and poison-typed values. A missing required argument returns null;
// otherwise poison-typed values are propagated, with analysis errors taking priority over FInvalid.
//
// When your intention is to test for whether a value is not-null (available), leverage the
// operator bool()
//
//		if (Value) { /* handle case when value is available */ }
//
// Otherwise, if you would like the value to be available and not FInvalid you should
// test for IsValid()
//
//		if (Value.IsValid()) {
//			/* handle case when the operations that produced the value were all succesful */
//		}
//
// Note: Frontends typically avoid testing values validity directly and instead check whether a computed value
// is poison (error or unresolved dependency) through FEmitter::Check before inspecting it.
struct FValueRef
{
	// Default constructor. Creates an invalid reference.
	FValueRef() {}

	// Constructs from a value pointer.
	FValueRef(FValue* Value) : Value{ Value } {}

	// Constructs from a value pointer and its frontend source tag.
	FValueRef(FValue* Value, const void* Source) : Value{ Value }, Source{ Source } {}

	// Returns whether this references a non-null value.
	operator bool() const { return Value != nullptr; }

	// Returns the referenced value, which must be non-null.
	operator FValue*() const { return Value; }

	// Returns the referenced value, which must be non-null.
	FValue* operator->() const { return Value; }
	
	// Checks if the reference holds a non-null value other than FInvalid.
	UE_API bool IsValid() const;

	// Checks if the reference holds FInvalid.
	UE_API bool IsInvalid() const;

	// Checks if the referenced value has poison type.
	UE_API bool IsPoison() const;
	
	// Checks if the reference holds a value without poison type.
	UE_API bool IsNotPoison() const;

	// Checks if the reference is null or holds a value with poison type.
	UE_API bool IsNullOrPoison() const;

	// Creates a new reference with the same source but a different value.
	UE_API FValueRef To(FValue* Value) const;

	// Returns a value ref with bPassthrough added.
	FValueRef AsPassthrough() const { FValueRef Ref = *this;  Ref.bPassthrough = true;  return Ref; }

	// Equality/inequality operators
	bool operator==(const FValueRef Other) const { return Value == Other.Value; }
	bool operator!=(const FValueRef Other) const { return Value != Other.Value; }
	
	// The referenced value.
	FValue* Value{};

	// Opaque frontend tag of where this value was read from, if any. MIR only carries and compares it, and hands it to
	// the frontend to format errors.
	const void* Source{};

	// ApplyPrecisionMarkup checks this flag to decide whether to emit an FPrecisionCast wrapper to hold precision flags
	// for a value generated by a verbatim pass through of an existing value.  Necessary to avoid modifying precision
	// flags of the original FValue, which would affect all other instances of the value.
	bool bPassthrough = false;
};

// An assignment to an aggregate attribute, used when constructing an aggregate instance.
struct FAttributeAssignment
{
	// Then name of the assigned aggregate attribute.
	FName Name;

	// The value it is assigned to.
	FValueRef Value;
};

// Describes a user-specified function.
struct FFunctionDesc
{
	// The function name, used for debugging purposes and referenced in the generated HLSL. 
	FStringView Name{};

	// The function return type.
	FType ReturnType{};

	// The number of parameters that are input-only.
	uint32 NumInputOnlyParams{};

	// The number of input-output parameters after the input-only parameters.
	uint32 NumInputOutputParams{};

	// The number of output-only parameters after the input-output parameters.
	uint32 NumOutputOnlyParams{};

	// Array of descriptions of the function parameters.
	FFunctionParameter Parameters[MIR::MaxNumFunctionParameters];

	// Array of user-specified defines to declare before this function.
	TConstArrayView<FFunctionHLSLDefine> Defines;

	// Array of user-specified #include directives to declare before this function.
	TConstArrayView<FStringView> Includes;

	// Whether the function has no effect other than computing its value from its arguments: identical calls are shared
	// and may move, e.g. out of a loop. Otherwise each call runs where it is emitted, e.g. one that may discard the pixel.
	bool bPure = false;

	// Pushes an input-only parameter and returns whether there was an available free parameter to push this one into.
	UE_API bool PushInputOnlyParameter(FName Name, FType Type);
	
	// Pushes an input-output parameter and returns whether there was an available free parameter to push this one into.
	UE_API bool PushInputOutputParameter(FName Name, FType Type);
	
	// Pushes an output-only parameter and returns whether there was an available free parameter to push this one into.
	UE_API bool PushOutputOnlyParameter(FName Name, FType Type);

	// Returns the total number of parameters.
	uint32 GetNumParameters() const { return NumInputOnlyParams + NumInputOutputParams + NumOutputOnlyParams; }
};

// Describes a user-specified HLSL function.
struct FFunctionHLSLDesc : FFunctionDesc
{
	// The user-specified HLSL code inside the function body.
	FStringView Code{};

	// User-specified HLSL pasted as-is before the function (after includes). Intended for helper functions.
	FStringView Preamble{};
};

// Describes a user-specified function whose body is a graph of IR instructions, see FEmitter::BeginFunctionGraph.
// Defines and Includes do not apply to it.
struct FFunctionGraphDesc : FFunctionDesc
{
	// The stage the body is built and lowered for, pixel or compute.
	EStage BodyStage = Stage_Pixel;
};

// Helper structure to simplify passing attributes to texture sampling emitter functions that share the same attributes.
struct FTextureSampleAttributes
{
	// Specifies the precision of the texture fetch.
	EPrecisionFlags Precision { EPrecisionFlags::None };

	// Specifies which sampler source mode to use. By default SSM_FromTextureAsset.
	ESamplerSourceMode SamplerSourceMode { SSM_FromTextureAsset };
	
	// Specifies which sampler type to use. By default SAMPLERTYPE_MAX, which reads the texture as SAMPLERTYPE_Color.
	EMaterialSamplerType SamplerType { SAMPLERTYPE_MAX };

	/** Point sample the physical texture */
	bool bPointSample : 1 { false };
};

// The view mip bias a texture sample adds to its mip selection, whose values the frontend provides; none if Bias is
// unset. Reads through the view's shared samplers get it from their sampler state instead of in code.
struct FTextureViewMipBias
{
	// The bias added to the mip level (float).
	FValueRef Bias;

	// The scale of the texture coordinate derivatives equivalent to Bias (float); exp2(Bias) if unset.
	FValueRef DerivativeScale;

	bool IsSet() const { return Bias.IsValid(); }
};

struct FEmitterParams
{
	// The empty module to emit into. Required.
	FModule* Module{};

	// Receives errors and emission events. Required.
	IFrontend* Frontend{};
};

// The FEmitter is a helper object responsible for emitting MIR values and instructions.
// Frontends use it to lower the high-level semantics of their source graph into lower-level MIR nodes,
// typically deriving from it to add the concepts specific to their graph (inputs, outputs, scopes, etc).
//
// During the emission process, the emitter automatically performs various
// simplifications and constant folding optimizations where possible.
//
// IMPORTANT: Users should *not* assume the exact MIR::FType of the FValue* returned
// by EmitXXX() functions. The emitter is free to optimize operations, which may
// result in a returned value having a different type than naively expected (e.g.,
// folding an operation into a constant).
//
// The emitter handles invalid inputs gracefully. If an operation is attempted
// with invalid arguments (e.g., acting on arguments of unexpected types), the emitter
// automatically returns the error as a poison-typed value (immediately reported in the strict
// profile, deferred to analysis in the compatibility mode; see Error). Emitter APIs propagate
// poison-typed values and combine poison-typed analysis errors without attempting the operation.
class FEmitter
{
public:
	UE_API explicit FEmitter(const FEmitterParams& Params);

	UE_NONCOPYABLE(FEmitter);

	/*--------------------------------- Error handling ---------------------------------*/

	// Returns whether the emitter is in a non-clean state (pending dependency or error).
	bool IsInvalid() const { return State != EState::None; }

	// Returns whether emission has an unresolved dependency, in which case the frontend should defer the work and
	// retry once the dependency resolves.
	bool IsPending() const { return State == EState::Pending; }

	// Reports an error using printf-like format and arguments to format the error message.
	// Returns the error as a poison-typed value so callers flow the failure to the expression
	// outputs (e.g. through UE_MIR_CHECK) rather than dropping it.
	template <typename... TArgs>
	[[nodiscard]] FValueRef Errorf(FValueRef Value, UE::Core::TCheckedFormatString<FString::FmtCharType, TArgs...> Format, TArgs... Args)
	{
		return Error(Value, FString::Printf(Format, Args...));
	}

	// Reports an error using printf-like format and arguments to format the error message.
	// Returns the error as a poison-typed value so callers flow the failure to the expression
	// outputs (e.g. through UE_MIR_CHECK) rather than dropping it.
	template <typename... TArgs>
	[[nodiscard]] FValueRef Errorf(UE::Core::TCheckedFormatString<FString::FmtCharType, TArgs...> Format, TArgs... Args)
	{
		return Error(FString::Printf(Format, Args...));
	}

	// Reports an error about Value, keeping its source and joining any error it already carries so the root cause is not
	// lost. In strict mode the error is reported immediately and FInvalid is returned; in compatibility mode a deferred
	// FAnalysisError is returned, reported only if it survives dead code elimination (like the legacy translator).
	[[nodiscard]] UE_API FValueRef Error(FValueRef Value, FStringView Message);

	// Like Error(Value, Message), about no value.
	[[nodiscard]] UE_API FValueRef Error(FStringView Message);

	// Returns null when no value is poison-typed. Reportable poison retains the non-FInvalid
	// operands in a poison-typed Nop for analysis. FInvalid alone stays a sentinel for silent-failure
	// fallbacks; unresolved input dependencies also propagate FInvalid. See also UE_MIR_CHECK.
	[[nodiscard]] UE_API FValueRef Check(TConstArrayView<FValueRef> Values);

	template <typename... TValues>
	[[nodiscard]] FValueRef Check(const TValues&... Values)
	{
		if constexpr (sizeof...(TValues) == 0)
		{
			return {};
		}
		else
		{
			FValueRef Refs[] = { Values... };
			return Check(TConstArrayView<FValueRef>(Refs));
		}
	}

	/*--------------------------------- Type handling ----------------------------------*/

	// Tries to find a common type between A and B.
	// The trivial case is when A and B are the same type, in which case that type is
	// the common type. When A and B are primitive, the common type is defined as the type
	// with the highest dimensions between the two and with a scalar kind that follows the
	// progression: bool -> int -> float
	// As an example, the common type between a float3 and a bool4 will be a float4.
	// Note; that this may cause a loss of data when casting from int to float.
	// It returns the common type if it exists, the poison type otherwise (no error is reported).
	UE_API FType TryGetCommonType(FType A, FType B);
	
	// Gets the common type between A and B into OutCommonType. Returns null on success, otherwise
	// the error value for the caller to flow (see UE_MIR_CHECK). Poison input types succeed with a
	// poison OutCommonType so poison propagates silently. See TryGetCommonType()
	[[nodiscard]] UE_API FValueRef GetCommonType(FType A, FType B, FType& OutCommonType);

	// Gets the common type between the specified values types into OutCommonType. Note that values
	// in this array are allowed to be null/poison.
	// See GetCommonType(FType A, FType B, FType& OutCommonType)
	[[nodiscard]] UE_API FValueRef GetCommonType(TConstArrayView<FValueRef> Values, FType& OutCommonType);

	/*---------------------------------- Value checks ----------------------------------*/

	// Validates that the value is of given type kind.
	// If the value is missing or its type does not have the given kind, it returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef CheckTypeIsKind(FValueRef Value, ETypeKind Kind);
	
	// Validates that the value is of a primitive type. If not, returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef CheckIsPrimitive(FValueRef Value);
	
	// Validates that the value is of an arithmetic type (int or float). Returns the error value otherwise (see Error).
	[[nodiscard]] UE_API FValueRef CheckIsArithmetic(FValueRef Value);

	// Validates that the value is of a boolean type. If not, returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef CheckIsBoolean(FValueRef Value);

	// Validates that the value is of a integral type. If not, returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef CheckIsInteger(FValueRef Value);

	// Validates that the value is a scalar. If not, returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef CheckIsScalar(FValueRef Value);

	// Validates that the value is a vector. If not, returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef CheckIsVector(FValueRef Value);

	// Validates that the value is a vector of number of components between specified min/max.
	// If not, returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef CheckIsVector(FValueRef Value, int32 MinNumComponents, int32 MaxNumComponents);

	// Validates that the value is either a scalar or a vector. Returns the error value otherwise (see Error).
	[[nodiscard]] UE_API FValueRef CheckIsScalarOrVector(FValueRef Value);
	
	// Validates that the value is a matrix. If not, returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef CheckIsMatrix(FValueRef Value);

	// Retrieves the texture value flowing into given input.
	// If the value is missing or cannot be cast to a texture, it returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef CheckIsTexture(FValueRef Value);

	// Validates that the value is of an aggregate type. If not, returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef CheckIsAggregate(FValueRef Value, const FAggregate* Aggregate = nullptr);

	// Returns whether Value is a constant or a composite of constants. Null and poison return false.
	[[nodiscard]] UE_API bool IsConstant(FValueRef Value) const;

	// Read an exact-type constant scalar without reporting errors or converting types.
	// Return false for null, poison, non-constant or mismatched types, leaving the output unchanged.
	[[nodiscard]] UE_API bool TryGetConstantBool(FValueRef Value, bool& bOutValue) const;
	[[nodiscard]] UE_API bool TryGetConstantInt(FValueRef Value, TInteger& OutValue) const;
	[[nodiscard]] UE_API bool TryGetConstantFloat(FValueRef Value, TFloat& OutValue) const;
	[[nodiscard]] UE_API bool TryGetConstantDouble(FValueRef Value, TDouble& OutValue) const;

	// Read an exact-type constant scalar, initializing the output to zero (false for bool).
	// Null reads as zero. Return null on success, otherwise the error value for the caller to flow, e.g.
	//
	//    bool bConstant;
	//    UE_MIR_CHECK(Em, Em.ToConstantBool(Value, bConstant));
	//
	[[nodiscard]] UE_API FValueRef ToConstantBool(FValueRef Value, bool& bOutValue);
	[[nodiscard]] UE_API FValueRef ToConstantInt(FValueRef Value, TInteger& OutValue);
	[[nodiscard]] UE_API FValueRef ToConstantFloat(FValueRef Value, TFloat& OutValue);
	[[nodiscard]] UE_API FValueRef ToConstantDouble(FValueRef Value, TDouble& OutValue);

	/*------------------------------- Constants emission -------------------------------*/

	// Converts the given UE::Shader::FValue to a MIR constant value and returns it.
	[[nodiscard]] UE_API FValueRef ConstantFromShaderValue(const UE::Shader::FValue& InValue);

	// Emits a default value of given type (zero initialized).
	[[nodiscard]] UE_API FValueRef ConstantDefault(FType Type);

	// Emits a scalar constant value of given kind with value 0 and returns it.
	[[nodiscard]] UE_API FValueRef ConstantZero(EScalarKind Kind);

	// Emits a constant of the given primitive type with all components set to 0.
	[[nodiscard]] UE_API FValueRef ConstantZero(FType Type);

	// Emits an all-zero constant with Value's primitive type, forwarding null or poison values.
	[[nodiscard]] UE_API FValueRef ConstantZeroLike(FValueRef Value);

	// Emits a scalar constant value of given kind with value 1 and returns it.
	[[nodiscard]] UE_API FValueRef ConstantOne(EScalarKind Kind);

	// Emits a constant of the given primitive type with all components set to 1.
	[[nodiscard]] UE_API FValueRef ConstantOne(FType Type);

	// Emits an all-one constant with Value's primitive type, forwarding null or poison values.
	[[nodiscard]] UE_API FValueRef ConstantOneLike(FValueRef Value);
	
	// Casts the given float value to the given scalar kind and returns its value.
	[[nodiscard]] UE_API FValueRef ConstantScalar(EScalarKind Kind, TDouble Value);

	// Returns the constant boolean scalar `true`.
	[[nodiscard]] UE_API FValueRef ConstantTrue();

	// Returns the constant boolean scalar `false`.
	[[nodiscard]] UE_API FValueRef ConstantFalse();

	// Returns the given constant boolean scalar.
	[[nodiscard]] UE_API FValueRef ConstantBool(bool InX);

	// Returns the constant string Text, e.g. a name read while building the module. Equal strings, case included, are the
	// same constant. Text must not contain null characters (the constant is kept null terminated). A string reaching
	// generated code is an analysis error.
	[[nodiscard]] UE_API FValueRef ConstantString(FStringView Text);

	// Emits a constant bool 2D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantBool2(bool InX, bool InY);

	// Emits a constant bool 3D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantBool3(bool InX, bool InY, bool InZ);

	// Emits a constant bool 4D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantBool4(bool InX, bool InY, bool InZ, bool InW);

	// Returns the given constant integer scalar.
	[[nodiscard]] UE_API FValueRef ConstantInt(TInteger InX);
	
	// Emits a constant integer 2D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantInt2(UE::Math::TIntVector2<TInteger> InValue);
	
	// Emits a constant integer 3D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantInt3(UE::Math::TIntVector3<TInteger>  InValue);

	// Emits a constant integer 4D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantInt4(UE::Math::TIntVector4<TInteger>  InValue);

	// Returns the given constant float scalar.
	[[nodiscard]] UE_API FValueRef ConstantFloat(TFloat InX);

	// Emits a constant float 2D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantFloat2(UE::Math::TVector2<TFloat> InValue);

	// Emits a constant float 3D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantFloat3(UE::Math::TVector<TFloat> InValue);

	// Emits a constant float 4D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantFloat4(UE::Math::TVector4<TFloat> InValue);

	// Returns the given constant LWC scalar.
	[[nodiscard]] UE_API FValueRef ConstantDouble(TDouble InX);

	// Emits a constant double 2D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantDouble2(UE::Math::TVector2<TDouble> InValue);

	// Emits a constant double 3D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantDouble3(UE::Math::TVector<TDouble> InValue);

	// Emits a constant double 4D column vector and returns it.
	[[nodiscard]] UE_API FValueRef ConstantDouble4(UE::Math::TVector4<TDouble> InValue);

	/*--------------------- Other non-instruction values emission ---------------------*/

	// Emits FInvalid (of type Poison).
	[[nodiscard]] UE_API FValueRef Invalid();

	// Emits an analysis error value.
	// The purpose of this value is to report an error during analysis if the analyzer
	// proves that the value is effectively used. This value is useful when combined with
	// others, especially the StageSwitch instruction in order to gate off certain operations
	// on specific stage.
	[[nodiscard]] UE_API FValueRef AnalysisError(FType Type, FStringView Message);

	// Emits a new primitive uniform, distinct from any other: a scalar or a vector.
	// The analysis allocates it in the uniform table of the entry points reading it.
	[[nodiscard]] UE_API FValueRef PrimitiveUniform(FType Type);

	// Emits a new texture uniform of the given texture type (built-in or user-defined), bound to the given object.
	[[nodiscard]] UE_API FValueRef TextureUniform(FType Type, UObject* Texture);

	// Emits a new texture collection uniform of the texture collection type or of a user-defined type.
	// MIR_TODO: move texture collections to the frontend.
	[[nodiscard]] UE_API FValueRef TextureCollectionUniform(FType Type, UTextureCollection* TextureCollection);

	// Resolves a member texture from a collection at the runtime Index. MemberType is the MIR type of the member
	// being read (must be one of MakeTexture2D / TextureCube / Texture2DArray / TextureCubeArray / Texture3D).
	[[nodiscard]] UE_API FValueRef TextureFromCollection(FValueRef Collection, FValueRef Index, FType MemberType);

	// Returns the runtime entry count of a collection as an int scalar.
	[[nodiscard]] UE_API FValueRef TextureCollectionCount(FValueRef Collection);

	// Emits a custom primitive data value with given index.
	[[nodiscard]] UE_API FValueRef CustomPrimitiveData(uint32 PrimitiveDataIndex);

	/*----------------------------- Instructions emission -----------------------------*/
	
	// Emits an instruction that makes Arg an output of the entry point with given index. The outputs of an entry point
	// are evaluated in ascending Priority order, then by name. Arg is reduced to its value in the stage of the entry
	// point (see FValue::GetStageValue), and the returned instruction holds that value in FRootOutput::Arg.
	// An output that starts dead is left out of the entry point unless an extern of a later stage marks it live during
	// analysis (see FExternAnalysisContext::MarkLive).
	UE_API FRootOutput* RootOutput(int32 EntryPointIndex, FStringView Name, FValueRef Arg, int32 Priority = 0, ERootOutputLiveness Liveness = ERootOutputLiveness::StartsLive);
	
	// Emits a 2D column vector from X and Y scalars.
	[[nodiscard]] UE_API FValueRef Vector2(FValueRef X, FValueRef Y);

	// Emits a 3D column vector concatenating A, B and C components.
	// Note: A, B and C can be scalars or vectors, but the sum of all components from A, B and possibly C must be 3.
	[[nodiscard]] UE_API FValueRef Vector3(FValueRef A, FValueRef B, FValueRef C = {});

	// Emits a 4D column vector concatenating A, B, C and D components.
	// Note: A, B, C and D can be scalars or vectors, but the sum of all components from A, B and possibly C and D must be 4.
	[[nodiscard]] UE_API FValueRef Vector4(FValueRef A, FValueRef B, FValueRef C = {}, FValueRef D = {});

	// Emits a vector putting together all the components of given arguments.
	// Arguments can be individual scalars or vectors themselves, but the concatenation of all their components cannot exceed 4 dimensions.
	// Example: calling this function with a (float, float2) will result in a float3.
	[[nodiscard]] UE_API FValueRef Vector(FValueRef A, FValueRef B, FValueRef C = {}, FValueRef D = {});

	// Constructs an aggregate value using the provided aggregate definition.
	// The resulting value has default-initialized attributes.
	[[nodiscard]] UE_API FValueRef Aggregate(const FAggregate* InAggregate);

	// Constructs an aggregate value using the given type and prototype, and initializes it with
	// the provided list of attribute values. Each value corresponds to an attribute in declaration order.
	// AttributeValues can be smaller than the number attributes in the aggregate. For excess attributes,
	// the value in the prototype (if provided) or default initialized otherwise.
	[[nodiscard]] UE_API FValueRef Aggregate(const FAggregate* InAggregate, FValueRef InPrototype, TConstArrayView<FValueRef> AttributeValues);

	// Constructs an aggregate value using the given type and prototype, initializing its attributes using the provided assignments.
	// Each assignment specifies the target attribute and its initial value.
	// Unassigned attributes use the value in the prototype (if provided) or default initialized otherwise.
	[[nodiscard]] UE_API FValueRef Aggregate(const FAggregate* InAggregate, FValueRef InPrototype, TConstArrayView<FAttributeAssignment> AttributeAssignments);

	// Returns the tuple type with the given element types, recorded and deduplicated in the module. Elements must be
	// storable (see FType::IsStorable) and not column vectors.
	[[nodiscard]] UE_API FType TupleType(TConstArrayView<FType> Elements);

	// Constructs a tuple value holding the given elements in order. Its type is the tuple of the element types.
	// Elements can be primitives, aggregates or tuples. Returns null if any element is null, and the error value if any is
	// poison or of another type.
	[[nodiscard]] UE_API FValueRef Tuple(TConstArrayView<FValueRef> Elements);

	// Constructs a tuple value from two or more elements, see Tuple(TConstArrayView<FValueRef>).
	template <typename... TValueRefs>
	[[nodiscard]] FValueRef Tuple(FValueRef First, FValueRef Second, TValueRefs... Rest)
	{
		const FValueRef Elements[] = { First, Second, FValueRef(Rest)... };
		return Tuple(TConstArrayView<FValueRef>(Elements));
	}

	// Emits a mathematical operation instruction with given operator and arguments.
	// Note: This function will try to simplify the operation at translation time if possible.
	//       The returned value is therefore not guaranteed to be an FOperator instruction instance.
	[[nodiscard]] UE_API FValueRef Operator(EOperator Operator, FValueRef A, FValueRef B = {}, FValueRef C = {});
	
	// Emits a branch instruction.
	// When the result of the Condition argument is true, the instruction will evaluate
	// the True argument, otherwise the False argument.
	// This instruction will place the as much of the other instructions whose results
	// serve the computation of True or False within separate inner scopes, in order to
	// avoid unnecessarily computing the inactive argument.
	[[nodiscard]] UE_API FValueRef Branch(FValueRef Condition, FValueRef True, FValueRef False);

	// Evaluates to the value of InCases[Selector], or to InDefault when Selector is not in [0, InCases.Num()).
	// InSelector must be an integer scalar. The values are cast to their common type, which must be a primitive, an
	// aggregate or a tuple. Only the selected value is evaluated: what each value alone depends on is placed in a block of
	// its own. An aggregate is selected whole, whatever its attributes are flagged with. A screen-space derivative placed
	// in such a block is an error unless InSelector is uniform, see FSwitch. At most FSwitch::MaxNumCases cases.
	[[nodiscard]] UE_API FValueRef Switch(FValueRef InSelector, TConstArrayView<FValueRef> InCases, FValueRef InDefault, ESelectionControlHint InControlHint = ESelectionControlHint::Default);

	// Opens a loop with fold semantics, whose iterations each compute the value of the next iteration from the current one.
	// Returns the iteration value, i.e. the value at the beginning of the current iteration, which also identifies the loop.
	// Build the loop body from it and from LoopIterationIndex(), then close the loop with Loop(). Values depending on the
	// loop must only flow out of it through Loop(), which the analyzer verifies.
	// Type is the type of the iteration value and of the loop result, and must be a primitive, an aggregate or a tuple.
	//
	//    FValueRef Value = Em.LoopIterationValue(FType::MakeFloatScalar());
	//    FValueRef Sum = Em.Loop(Value, Em.ConstantFloat(0.0f), Em.ConstantInt(8), Em.Add(Value, Em.CastToFloat(Em.LoopIterationIndex(Value), 1)));
	//
	[[nodiscard]] UE_API FValueRef LoopIterationValue(FType Type);

	// Returns the index of the current iteration of the given loop, an integer scalar in [0, Count).
	[[nodiscard]] UE_API FValueRef LoopIterationIndex(FValueRef IterationValue);

	// Closes the given loop, starting at Init and running Count iterations with Next being the value of the next iteration.
	// Init and Next are cast to the type of the loop. Count must be a non-negative constant convertible to an integer scalar.
	// The total number of iterations of the loops is bounded by the analysis MaxLoopIterations.
	// The optional Condition, computed by the loop body and cast to a boolean scalar, stops the loop after the current
	// iteration when false. InControlHint is a hint to the shader compiler on whether to unroll the loop.
	// Returns the iteration value after the last iteration.
	[[nodiscard]] UE_API FValueRef Loop(FValueRef IterationValue, FValueRef Init, FValueRef Count, FValueRef Next, FValueRef Condition = {}, ELoopControlHint InControlHint = ELoopControlHint::Default);

	// Casts the given value to the specified target type. Returns the error value if the cast is invalid (see Error).
	[[nodiscard]] UE_API FValueRef Cast(FValueRef Value, FType TargetType);
	
	// Casts the given primitive value to a scalar preserving the same ScalarKind.
	// Note: If this is a vector, it will convert to its first component.
	[[nodiscard]] UE_API FValueRef CastToScalar(FValueRef Value);

	// Casts the given primitive value to a row vector of specified columns preserving the same ScalarKind.
	[[nodiscard]] UE_API FValueRef CastToVector(FValueRef Value, int32 NumColumns);

	// Casts the given primitive value to a given scalar kind, maintaining the same
	// number of rows and columns.
	[[nodiscard]] UE_API FValueRef CastToScalarKind(FValueRef Value, EScalarKind ToScalarKind);
	[[nodiscard]] UE_API FValueRef CastToBoolKind(FValueRef Value);
	[[nodiscard]] UE_API FValueRef CastToIntKind(FValueRef Value);
	[[nodiscard]] UE_API FValueRef CastToFloatKind(FValueRef Value);

	// These functions cast the given value to the a primitive scalar or column vector type of given rows.
	// If the value is missing or cannot be cast to the requested primitive type, these return the error value (see Error).
	[[nodiscard]] UE_API FValueRef CastToBool(FValueRef Value, int NumColumns);
	[[nodiscard]] UE_API FValueRef CastToInt(FValueRef Value, int NumColumns);
	[[nodiscard]] UE_API FValueRef CastToFloat(FValueRef Value, int NumColumns);

	// Applies texture address modes to an LWC coordinate while demoting it to float.
	[[nodiscard]] UE_API FValueRef ApplyTextureAddressMode(FValueRef TexCoord, TextureAddress AddressX, TextureAddress AddressY, TextureAddress AddressZ);
	
	// Extracts the component with given index from the given argument value.
	// The argument value must be a primitive, an aggregate or a tuple, otherwise it returns the error value
	// (see Error). Primitives yield a scalar, aggregates the attribute and tuples the element at Index.
	[[nodiscard]] UE_API FValueRef Subscript(FValueRef Value, int32 Index);

	// Wraps Value in a precision only passthrough whose PrecisionFlags can be set independently of the original value.
	// Used by ApplyPrecisionMarkup when explicit Half/Full markup needs to land on a pass through result
	// (FValueRef::bPassthrough) without ORing into the shared FValue's PrecisionFlags and affecting unrelated uses.
	// MarkupFlags is stored in the hashed region of the value so calls with different markup stay separate.
	// Non-primitive values (textures) are not wrapped. The markup is added to their underlying value and Value is returned as is.
	[[nodiscard]] UE_API FValueRef PrecisionCast(FValueRef Value, MIR::EPrecisionFlags MarkupFlags);

	// Applies explicit precision markup (e.g. a node's Half/Full setting) to Value, returning the value to use in its place.
	// Values reused from elsewhere and tuples are wrapped in a precision cast so the markup only applies to this reference.
	[[nodiscard]] UE_API FValueRef ApplyPrecisionMarkup(FValueRef Value, MIR::EPrecisionFlags Markup);

	// Swizzles the given argument by given mask.
	// The argument value must be a scalar or vector type. If the operation is invalid on
	// given argument and mask it returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef Swizzle(FValueRef Value, FSwizzleMask Mask);

	// Transposes the given MxN primitive value into the NxM result.
	// Note if Value is a row-vector, returns a column-vector and viceversa.
	// If Value is not a primitive type, returns the error value (see Error).
	[[nodiscard]] UE_API FValueRef Transpose(FValueRef Value);

	// Emits a stage switch instruction. Use this instruction to select a different value
	// in each execution stage.
	// Note: ValuePerStage must have no more than MIR::NumStages elements.
	[[nodiscard]] UE_API FValueRef StageSwitch(FType Type, FValueRef VertexValue, FValueRef PixelValue, FValueRef ComputeValue);
	[[nodiscard]] UE_API FValueRef StageSwitch(FType Type, TConstArrayView<FValueRef> ValuePerStage);

	// Emits a NOP instruction that behaves as a default value of Arg type, but will still
	// cause Arg to be analyzed. Use it when you want Arg to be analyzed (to record side effects
	// on the module), but not evaluated. 
	[[nodiscard]] UE_API FValueRef Nop(FValueRef Arg);

	// Analyzes any number of operands without evaluating them. Type is the primitive default-result
	// type, or poison when retaining a failed operation's dependencies. Poison operands are retained.
	// Nested Nops are flattened and operands are uniqued and ordered by address for deduplication.
	[[nodiscard]] UE_API FValueRef Nop(FType Type, TConstArrayView<FValueRef> Arguments);

	// Emits a side-effect instruction that forwards Passthrough as its result while keeping SideEffect live in the block.
	// SideEffect should be a void instruction that would otherwise be eliminated by DCE.
	[[nodiscard]] UE_API FValueRef SideEffect(FValueRef Passthrough, FValueRef SideEffect);

	// Emits a texture gather instruction.
	// 
	// @param Texture The texture to sample.
	// @param TexCoord The UV coordinates at which to sample the texture.
	// @param GatherMode What channel to gather (any ::GatherXXX value).
	// @param BaseAttributes Base sampling attributes for sampler source and type.
	[[nodiscard]] UE_API FValueRef TextureGather(FValueRef Texture, FValueRef TexCoord, ETextureReadMode GatherMode, const FTextureSampleAttributes& BaseAttributes);

	// Emits a texture sample instruction.
	// 
	// @param Texture The texture to sample.
	// @param TexCoord The UV coordinates at which to sample the texture.
	// @param ViewMipBias The view mip bias to add to the mip selection, none if unset.
	// @param BaseAttributes Base sampling attributes for sampler source and type.
	[[nodiscard]] UE_API FValueRef TextureSample(FValueRef Texture, FValueRef TexCoord, const FTextureViewMipBias& ViewMipBias, const FTextureSampleAttributes& BaseAttributes);

	// Emits a texture sample instruction with a manually given mip level.
	// 
	// @param Texture The texture to sample.
	// @param TexCoord The UV coordinates at which to sample the texture.
	// @param MipLevel Which mip level to use for this sample.
	// @param ViewMipBias The view mip bias to add to the mip selection, none if unset.
	// @param BaseAttributes Base sampling attributes for sampler source and type.
	[[nodiscard]] UE_API FValueRef TextureSampleLevel(FValueRef Texture, FValueRef TexCoord, FValueRef MipLevel, const FTextureViewMipBias& ViewMipBias, const FTextureSampleAttributes& BaseAttributes);

	// Emits a texture sample instruction with bias added to the automatically selected mip level.
	// 
	// @param Texture The texture to sample.
	// @param TexCoord The UV coordinates at which to sample the texture.
	// @param MipBias The bias to add to the automatically selected mip level.
	// @param ViewMipBias The view mip bias to add to the mip selection, none if unset.
	// @param BaseAttributes Base sampling attributes for sampler source and type.
	[[nodiscard]] UE_API FValueRef TextureSampleBias(FValueRef Texture, FValueRef TexCoord, FValueRef MipBias, const FTextureViewMipBias& ViewMipBias, const FTextureSampleAttributes& BaseAttributes);
	
	// Emits a texture sample instruction using user provided partial derivatives.
	// 
	// @param Texture The texture to sample.
	// @param TexCoord The UV coordinates at which to sample the texture.
	// @param TexCoordDdx The partial derivative of the texture coordinates along the screen space x axis.
	// @param TexCoordDdy The partial derivative of the texture coordinates along the screen space y axis.
	// @param ViewMipBias The view mip bias to add to the mip selection, none if unset.
	// @param BaseAttributes Base sampling attributes for sampler source and type.
	[[nodiscard]] UE_API FValueRef TextureSampleGrad(FValueRef Texture, FValueRef TexCoord, FValueRef TexCoordDdx, FValueRef TexCoordDdy, const FTextureViewMipBias& ViewMipBias, const FTextureSampleAttributes& BaseAttributes);

	// Emits the partial derivative of given value.
	// This function differentiates the given value with respect to the given axis.
	// If differentiation is not possible, it returns the error value (see Error).
	// This API can be used regardless of the stages value will execute in. Hardware partial
	// derivatives will be used by default where available. If not available, the analytical
	// derivative will be computed instead.
	// @param Value The value to differentiate.
	// @param Axis The axis along which to compute the partial derivative (X for ddx, Y for ddy).
	// @return A new FValueRef representing the partial derivative, or the error value if differentiation fails.
	[[nodiscard]] UE_API FValueRef PartialDerivative(FValueRef Value, EDerivativeAxis Axis);

	// Computes and emits the analytical partial derivative of a given value.
	// @param Value The value to differentiate.
	// @param Axis The axis along which to compute the partial derivative (X for ddx, Y for ddy).
	// @return The analytical derivative; an error value for unsupported types or externs (see Error);
	//         null when no analytical form is available; or the input itself if it has poison type.
	[[nodiscard]] UE_API FValueRef AnalyticalPartialDerivative(FValueRef Value, EDerivativeAxis Axis);

	// Like AnalyticalPartialDerivative, but does not report when the value has no analytical form.
	// Use this when the caller has a graceful fallback (e.g. hardware derivatives) and a null
	// return is expected, not an error.
	// @param Value The value to differentiate.
	// @param Axis The axis along which to compute the partial derivative (X for ddx, Y for ddy).
	// @return The analytical derivative; FInvalid when the value's type cannot be differentiated;
	//         null, silently, when the value has no analytical form; or the input itself if it has
	//         poison type.
	[[nodiscard]] UE_API FValueRef TryAnalyticalPartialDerivative(FValueRef Value, EDerivativeAxis Axis);

	// Creates a vertex to pixel interpolator for the given value.
	// The result uses VertexValue directly in the vertex stage and its interpolated value in the pixel and compute stages.
	[[nodiscard]] UE_API FValueRef VertexInterpolator(FValueRef VertexValue);

	// Emits an extern instruction based on a user-specified definition struct.
	// An extern instruction is how you can extend MIR capabilities from the outside. An extern instruction implements a well-defined
	// interface (specified by the MIR::CExternDefinition concept) and provides a way to build functionality not natively offered by the
	// MIR instruction set. For example, material-specific rendering features are implemented through externs rather than by extending MIR
	// itself. The MIR module builder treats extern instructions as black boxes, but can still work with them through their interface.
	// To emit an extern instruction, you need to provide a "definition", meaning a concrete POD struct that implements the extern concept.
	// Parameters:
	//    - `DefinitionPrototype` is an instance of the TDefinition struct you provide. This is moved into the emitted extern instruction's
	//      own buffer.
	//    - With `Arguments`, you can specify zero or more FValueRef arguments to provide to the extern instruction.
	// For more usage and general information, see `MIR::CExternDefinition`.
	template <CExternDefinition TDefinition, typename... TArguments>
	requires (std::same_as<TArguments, FValueRef> && ...)
	[[nodiscard]] FValueRef Extern(TDefinition DefinitionPrototype, TArguments... Arguments);

	// Defines a user-specified HLSL function to embed in the generated HLSL when generated IR Module is translated to HLSL.
	// This will create a local function with the specified description. You can issue calls to the returned functions using the Call() API.
	UE_API FFunction* FunctionHLSL(const FFunctionHLSLDesc& Desc);

	// Emits a call to a specified user function using specified input arguments.
	// Note that the InputArguments must provide an argument for *all* function input parameters (that is including the input-output ones).
	[[nodiscard]] UE_API FValueRef Call(FFunction* Function, TConstArrayView<FValueRef> InputArguments);

	// Emits an instruction that retrieves the output parameter value from a function call.
	[[nodiscard]] UE_API FValueRef CallParameterOutput(FValueRef Call, uint32 ParameterIndex);

	// Declares a graph-bodied user function: assigns it a module-unique id and a dedicated entry point holding its
	// body, for the stage in InDesc.BodyStage. Only input-only parameters are supported. Build the body reading
	// parameters with FunctionParameter(Function, Index), finish it with EndFunctionGraph, then call it with Call().
	// Returns null after reporting an error.
	// The body is analyzed in its own entry point when the first call to it is analyzed, and the call carries the graph
	// properties of the body. The caller is responsible for calls in a loop: the derivative check against divergent
	// control flow and the loop iteration budget only see the body, not the loop around its call.
	UE_API FFunction* BeginFunctionGraph(FFunctionGraphDesc const& InDesc);

	// Emits the value of input parameter InIndex of the given graph function.
	[[nodiscard]] UE_API FValueRef FunctionParameter(FFunction const* InFunction, int32 InIndex);

	// Terminates a graph function body with InReturnValue, cast to the declared return type, as the single output of the body entry point.
	// Returns false after reporting an error.
	UE_API bool EndFunctionGraph(FFunction* InFunction, FValueRef InReturnValue);
	
	/*--------------------------- Unary operators shortcuts ----------------------------*/

	[[nodiscard]] FValueRef BitwiseNot(FValueRef A) { return Operator(UO_BitwiseNot, A); }
	[[nodiscard]] FValueRef Negate(FValueRef A) { return Operator(UO_Negate, A); }
	[[nodiscard]] FValueRef Not(FValueRef A) { return Operator(UO_Not, A); }
	[[nodiscard]] FValueRef Abs(FValueRef A) { return Operator(UO_Abs, A); }
	[[nodiscard]] FValueRef ACos(FValueRef A) { return Operator(UO_ACos, A); }
	[[nodiscard]] FValueRef ACosh(FValueRef A) { return Operator(UO_ACosh, A); }
	[[nodiscard]] FValueRef ASin(FValueRef A) { return Operator(UO_ASin, A); }
	[[nodiscard]] FValueRef ASinh(FValueRef A) { return Operator(UO_ASinh, A); }
	[[nodiscard]] FValueRef ATan(FValueRef A) { return Operator(UO_ATan, A); }
	[[nodiscard]] FValueRef ATanh(FValueRef A) { return Operator(UO_ATanh, A); }
	[[nodiscard]] FValueRef Ceil(FValueRef A) { return Operator(UO_Ceil, A); }
	[[nodiscard]] FValueRef Cos(FValueRef A) { return Operator(UO_Cos, A); }
	[[nodiscard]] FValueRef Cosh(FValueRef A) { return Operator(UO_Cosh, A); }
	[[nodiscard]] FValueRef Exponential(FValueRef A) { return Operator(UO_Exponential, A); }
	[[nodiscard]] FValueRef Exponential2(FValueRef A) { return Operator(UO_Exponential2, A); }
	[[nodiscard]] FValueRef Floor(FValueRef A) { return Operator(UO_Floor, A); }
	[[nodiscard]] FValueRef Frac(FValueRef A) { return Operator(UO_Frac, A); }
	[[nodiscard]] FValueRef Length(FValueRef A) { return Operator(UO_Length, A); }
	[[nodiscard]] FValueRef Logarithm(FValueRef A) { return Operator(UO_Logarithm, A); }
	[[nodiscard]] FValueRef Logarithm2(FValueRef A) { return Operator(UO_Logarithm2, A); }
	[[nodiscard]] FValueRef Logarithm10(FValueRef A) { return Operator(UO_Logarithm10, A); }
	[[nodiscard]] FValueRef LWCTile(FValueRef A) { return Operator(UO_LWCTile, A); }
	[[nodiscard]] FValueRef Normalize(FValueRef A) { return Operator(UO_Normalize, A); }
	[[nodiscard]] FValueRef Reciprocal(FValueRef A) { return Operator(UO_Reciprocal, A); }
	[[nodiscard]] FValueRef Round(FValueRef A) { return Operator(UO_Round, A); }
	[[nodiscard]] FValueRef Rsqrt(FValueRef A) { return Operator(UO_Rsqrt, A); }
	[[nodiscard]] FValueRef Saturate(FValueRef A) { return Operator(UO_Saturate, A); }
	[[nodiscard]] FValueRef Sign(FValueRef A) { return Operator(UO_Sign, A); }
	[[nodiscard]] FValueRef Sin(FValueRef A) { return Operator(UO_Sin, A); }
	[[nodiscard]] FValueRef Sinh(FValueRef A) { return Operator(UO_Sinh, A); }
	[[nodiscard]] FValueRef Sqrt(FValueRef A) { return Operator(UO_Sqrt, A); }
	[[nodiscard]] FValueRef Tan(FValueRef A) { return Operator(UO_Tan, A); }
	[[nodiscard]] FValueRef Truncate(FValueRef A) { return Operator(UO_Truncate, A); }

	/*-------------------------- Binary operators shortcuts ----------------------------*/
	
	[[nodiscard]] FValueRef GreaterThan(FValueRef A, FValueRef B) { return Operator(BO_GreaterThan, A, B); }
	[[nodiscard]] FValueRef GreaterThanOrEquals(FValueRef A, FValueRef B) { return Operator(BO_GreaterThanOrEquals, A, B); }
	[[nodiscard]] FValueRef LessThan(FValueRef A, FValueRef B) { return Operator(BO_LessThan, A, B); }
	[[nodiscard]] FValueRef LessThanOrEquals(FValueRef A, FValueRef B) { return Operator(BO_LessThanOrEquals, A, B); }
	[[nodiscard]] FValueRef Equals(FValueRef A, FValueRef B) { return Operator(BO_Equals, A, B); }
	[[nodiscard]] FValueRef NotEquals(FValueRef A, FValueRef B) { return Operator(BO_NotEquals, A, B); }
	[[nodiscard]] FValueRef And(FValueRef A, FValueRef B) { return Operator(BO_And, A, B); }
	[[nodiscard]] FValueRef Or(FValueRef A, FValueRef B) { return Operator(BO_Or, A, B); }
	[[nodiscard]] FValueRef Add(FValueRef A, FValueRef B) { return Operator(BO_Add, A, B); }
	[[nodiscard]] FValueRef Subtract(FValueRef A, FValueRef B) { return Operator(BO_Subtract, A, B); }
	[[nodiscard]] FValueRef Multiply(FValueRef A, FValueRef B) { return Operator(BO_Multiply, A, B); }
	[[nodiscard]] FValueRef MatrixMultiply(FValueRef A, FValueRef B) { return Operator(BO_MatrixMultiply, A, B); }
	[[nodiscard]] FValueRef Divide(FValueRef A, FValueRef B) { return Operator(BO_DivideFast, A, B); }
	[[nodiscard]] FValueRef BitwiseAnd(FValueRef A, FValueRef B) { return Operator(BO_BitwiseAnd, A, B); }
	[[nodiscard]] FValueRef BitwiseOr(FValueRef A, FValueRef B) { return Operator(BO_BitwiseOr, A, B); }
	[[nodiscard]] FValueRef BitwiseXor(FValueRef A, FValueRef B) { return Operator(BO_BitwiseXor, A, B); }
	[[nodiscard]] FValueRef BitShiftLeft(FValueRef A, FValueRef B) { return Operator(BO_BitShiftLeft, A, B); }
	[[nodiscard]] FValueRef BitShiftRight(FValueRef A, FValueRef B) { return Operator(BO_BitShiftRight, A, B); }
	[[nodiscard]] FValueRef Fmod(FValueRef A, FValueRef B) { return Operator(BO_Fmod, A, B); }
	[[nodiscard]] FValueRef Max(FValueRef A, FValueRef B) { return Operator(BO_Max, A, B); }
	[[nodiscard]] FValueRef Modulo(FValueRef A, FValueRef B) { return Operator(BO_Modulo, A, B); }
	[[nodiscard]] FValueRef Min(FValueRef A, FValueRef B) { return Operator(BO_Min, A, B); }
	[[nodiscard]] FValueRef Step(FValueRef A, FValueRef B) { return Operator(BO_Step, A, B); }
	[[nodiscard]] FValueRef Dot(FValueRef A, FValueRef B) { return Operator(BO_Dot, A, B); }
	[[nodiscard]] FValueRef Cross(FValueRef A, FValueRef B) { return Operator(BO_Cross, A, B); }
	[[nodiscard]] FValueRef Atan2(FValueRef A, FValueRef B) { return Operator(BO_ATan2, A, B); }
	[[nodiscard]] FValueRef Pow(FValueRef A, FValueRef B) { return Operator(BO_Pow, A, B); }

	/*-------------------------- Ternary operators shortcuts ---------------------------*/

	[[nodiscard]] FValueRef Clamp(FValueRef A, FValueRef B, FValueRef C) { return Operator(TO_Clamp, A, B, C); }
	[[nodiscard]] FValueRef Lerp(FValueRef A, FValueRef B, FValueRef C) { return Operator(TO_Lerp, A, B, C); }
	[[nodiscard]] FValueRef Select(FValueRef A, FValueRef B, FValueRef C) { return Operator(TO_Select, A, B, C); }
	[[nodiscard]] FValueRef Smoothstep(FValueRef A, FValueRef B, FValueRef C) { return Operator(TO_Smoothstep, A, B, C); }

	/*---------------------- User Data & Pass through accessors  -----------------------*/
	
	// Returns the builder's user-data (same lifetime).
	FUserData& BuildUserData() { check(BuildUserDataPtr); return *BuildUserDataPtr; }
	
	// Returns the module's user-data (same lifetime).
	UE_API FUserData& ModuleUserData();

	// Returns the module values are emitted into.
	FModule& GetModule() const { return *Module; }

	// Returns the invalid value of the module, the one Invalid() emits, without its debug break.
	FInvalid* GetInvalid() const { return InvalidSentinel; }

	// Never null.
	IFrontend* GetFrontend() const { return Frontend; }

	// Returns true when the translator runs in compatibility mode, in which case
	// emission reproduces the legacy translator's behavior for maximum compatibility.
	bool IsCompatibilityMode() const { return bCompatibilityMode; }

	// Clears the pending and error state, before the frontend emits a new unit of work.
	void ResetState() { State = EState::None; }

	// Internal
	struct FPrivate;

protected:
	// Emission state, set by the frontend driving the emitter.
	enum class EState : uint8
	{
		None,
		Pending, // An unresolved dependency must be resolved before emission can continue.
		Error,   // An error was reported.
	};

	// Returns the next index to order error reports by.
	UE_API uint32 AllocateReportIndex();

	// Non-owning pointer to the builder's user data.
	FUserData* BuildUserDataPtr{};

	// Whether expression translation reproduces the legacy translator's behavior.
	bool bCompatibilityMode = true;

	// The vertex stage entry point evaluating the vertex interpolator writes, see VertexInterpolator().
	int32 VertexInterpolatorsEntryPointIndex = INDEX_NONE;

	// The IR module being built.
	MIR::FModule* Module{};

	// Never null.
	IFrontend* Frontend{};

private:
	friend class FFrontendOverrideScope;

	void SetFrontend(IFrontend* InFrontend) { Frontend = InFrontend; }

protected:
	// Current emission state.
	EState State = EState::None;

private:
	// A value of the deduplication set with its hash, so that probes and rehashes never hash a value again.
	struct FHashedValue
	{
		FValue* Value;
		uint32 Hash;
	};

	// Duplicates are allowed only to skip the search Add would make: a value is only added after a lookup missed it.
	struct FValueKeyFuncs : BaseKeyFuncs<FHashedValue, FHashedValue, /*bInAllowDuplicateKeys*/ true>
	{
		static const FHashedValue& GetSetKey(const FHashedValue& Element) { return Element; }
		// The hashes are compared first, most probes being for other values.
		static bool Matches(const FHashedValue& A, const FHashedValue& B) { return A.Hash == B.Hash && A.Value->Equals(B.Value); }
		static uint32 GetKeyHash(const FHashedValue& Key) { return Key.Hash; }
	};

	// For internal use. Exposed to UE_API because directly called from inline Extern template below.
	[[nodiscard]] UE_API FValueRef EmitPrototype_Internal(FValue& Value);

	// The value emitted when emission cannot produce a usable value, the first value of the module.
	FInvalid* InvalidSentinel{};

	// Global "true" constant.
	FValue* TrueConstant{};

	// Global "false" constant.
	FValue* FalseConstant{};

	// The set of all values previously emitted. It is used to avoid duplicating identical
	// values, explointing the strict SSA data-flow paradigm of MIR to efficiently reuse
	// calculations.
	TSet<FHashedValue, FValueKeyFuncs> ValueSet{};

	struct FAnalyticalDerivativeCacheEntry
	{
		FValueRef Result;
		bool bReportErrors = false;
	};

	// Cache for analytical partial derivative results, keyed by source value and axis.
	TMap<TTuple<FValue*, EDerivativeAxis>, FAnalyticalDerivativeCacheEntry> AnalyticalDerivativeCache;

	// Key funcs for deduplicating HLSL functions by content.
	struct FFunctionHLSLKeyFuncs : DefaultKeyFuncs<const FFunctionHLSL*>
	{
		static bool Matches(const FFunctionHLSL* A, const FFunctionHLSL* B) { return A->Equals(B); }
		UE_API static uint32 GetKeyHash(const FFunctionHLSL* Key);
	};

	// The set of unique HLSL functions emitted so far, used to deduplicate identical function definitions.
	TSet<FFunctionHLSL*, FFunctionHLSLKeyFuncs> FunctionHLSLSet{};

	// Next index assigned to an emitter-produced diagnostic.
	uint32 NextReportIndex = 0;

	// Per aggregate, the bit set of attributes that held a non-null value in any value built by Aggregate().
	// MIR_TODO: only MaterialAttributes custom outputs use this. Replace with an optional FAggregate callback
	// notifying the frontend of each attribute set by Aggregate(), so the material frontend can track the mask itself.
	TMap<const FAggregate*, uint64> NonNullAttributesMasks;

public:
	// Returns the bit set of attributes that held a non-null value in any value of given aggregate built by Aggregate().
	uint64 GetNonNullAttributesMask(const FAggregate* Aggregate) const { return NonNullAttributesMasks.FindRef(Aggregate); }
};

// While in scope, replaces an emitter's frontend and restores it on destruction. Calls are forwarded to the replaced
// frontend, so subclasses override only what they change, e.g. to add context to errors. Scopes nest, innermost first.
// The analysis is unaffected: it takes its frontend from FModuleAnalysisParams.
class FFrontendOverrideScope : public IFrontend
{
public:
	explicit FFrontendOverrideScope(FEmitter& InEmitter)
		: Emitter(InEmitter)
		, Previous(InEmitter.GetFrontend())
	{
		Emitter.SetFrontend(this);
	}

	virtual ~FFrontendOverrideScope()
	{
		check(Emitter.GetFrontend() == this);
		Emitter.SetFrontend(Previous);
	}

	UE_NONCOPYABLE(FFrontendOverrideScope);

	virtual FString FormatError(FStringView Message, TConstArrayView<const void*> Sources) override
	{
		return Previous->FormatError(Message, Sources);
	}

	virtual FString GetSourceName(const void* Source) const override
	{
		return Previous->GetSourceName(Source);
	}

	virtual void ReportError(FStringView Message, const FValue* Value, uint32 ReportIndex) override
	{
		Previous->ReportError(Message, Value, ReportIndex);
	}

	virtual void OnValueEmitted(const FValue* Value) override
	{
		Previous->OnValueEmitted(Value);
	}

	virtual void OnOperatorScalarized(const FValue* VectorResult, const FValue* ScalarResult) override
	{
		Previous->OnOperatorScalarized(VectorResult, ScalarResult);
	}

	virtual FString GetUniformName(const FValue* Uniform) const override
	{
		return Previous->GetUniformName(Uniform);
	}

private:
	FEmitter& Emitter;
	IFrontend* Previous;
};

// While in scope, prefixes the errors an emitter emits with the text Context returns, e.g. "Argument 'uv' of 'Sample': ".
// Context is only called on error. Nested scopes put the outermost context first.
class FErrorContextScope : public FFrontendOverrideScope
{
public:
	FErrorContextScope(FEmitter& InEmitter, TFunction<FString()> InContext)
		: FFrontendOverrideScope(InEmitter)
		, Context(MoveTemp(InContext))
	{
	}

	virtual FString FormatError(FStringView Message, TConstArrayView<const void*> Sources) override
	{
		FString WithContext = Context();
		WithContext += Message;
		return FFrontendOverrideScope::FormatError(WithContext, Sources);
	}

private:
	// Owned: the scope usually outlives the lambda it is made with.
	TFunction<FString()> Context;
};

//------------------------------------------------------------------------
//                        IMPLEMENTATION DETAILS
//------------------------------------------------------------------------

namespace Internal
{

template <int32 NumArguments>
struct TValueArgumentsArray
{
	FValue* Arguments[NumArguments];
};

template <>
struct TValueArgumentsArray<0>
{
};

template <typename TDefinition, int32 TNumArguments>
struct TConcreteExtern : FExtern, TValueArgumentsArray<TNumArguments>, TDefinition
{
	TConcreteExtern(TDefinition&& Definition) : TDefinition { MoveTemp(Definition) } {}

	static TDefinition& Get(FExtern *Self)
	{
		return *static_cast<TDefinition *>(static_cast<TConcreteExtern*>(Self));
	}

	static const TDefinition& Get(const FExtern *Self)
	{
		return *static_cast<const TDefinition *>(static_cast<const TConcreteExtern*>(Self));
	}
};

template <typename TDefinition, int32 TNumArguments>
struct TConcreteExternInterface
{
	using TMyConcreteExtern = TConcreteExtern<TDefinition, TNumArguments>;

	inline static const FExternImpl Instance =
	{
		.ByteSize = (uint32)sizeof(TMyConcreteExtern),

		.DefinitionTypeTag = GetTypeToken<TDefinition>(),

		.GetDefinition = +[] (const FExtern* Extern) -> const void*
		{
			return static_cast<const TDefinition*>(static_cast<const TMyConcreteExtern*>(Extern));
		},

		.GetArguments = +[] (const FExtern* Extern) -> TConstArrayView<FValue*>
		{
			if constexpr (TNumArguments > 0)
			{
				return { static_cast<const TMyConcreteExtern*>(Extern)->Arguments, TNumArguments };
			}
			else
			{
				return {};
			}
		},

		.SetArgument = +[] (FExtern* Extern, int32 Index, FValue* Value)
		{
			if constexpr (TNumArguments > 0)
			{
				static_cast<TMyConcreteExtern*>(Extern)->Arguments[Index] = Value;
			}
			else
			{
				checkNoEntry();
			}
		},

		.GetInfo = +[] (const FExtern* Extern) -> MIR::FExternInfo
		{
			return TMyConcreteExtern::Get(Extern).GetInfo();
		},

		.PreAnalyze = +[] (FExtern* Extern, FExternPreAnalysisContext& Context)
		{
			if constexpr (CExternHasPreAnalyze<TDefinition>)
			{
				TMyConcreteExtern::Get(Extern).PreAnalyze(Context);
			}
		},

		.Analyze = +[] (FExtern* Extern, FExternAnalysisContext& Context) {
			if constexpr (CExternHasAnalyze<TDefinition>)
			{
				TMyConcreteExtern::Get(Extern).Analyze(Context);
			}
		},

		.AnalyzeInStage = +[] (FExtern* Extern, FExternAnalysisContext& Context, EStage Stage)
		{
			if constexpr (CExternHasAnalyzeInStage<TDefinition>)
			{
				TMyConcreteExtern::Get(Extern).AnalyzeInStage(Context, Stage);
			}
		},
		
		.ToHLSL = +[] (const FExtern* Extern, FExternPrinterHLSL& Printer)
		{
			TMyConcreteExtern::Get(Extern).ToHLSL(Printer);
		},

		.EmitDebugInfo = +[] (const FExtern* Extern, FString& Out)
		{
			if constexpr (CExternHasEmitDebugInfo<TDefinition>)
			{
				TMyConcreteExtern::Get(Extern).EmitDebugInfo(Out);
			}
		},
	};
};

} // namespace Internal

// Implementation of FEmitter::Extern
template <CExternDefinition TDefinition, typename... TArguments>
requires (std::same_as<TArguments, FValueRef> && ...)
FValueRef FEmitter::Extern(TDefinition DefinitionPrototype, TArguments... Arguments)
{
	if constexpr (sizeof...(Arguments) > 0)
	{
		// Standard argument propagation: null yields null, while poison-typed errors are joined.
		if ((!FValueRef{ Arguments } || ...))
		{
			return FValueRef{};
		}
		if (FValueRef ErrorValue = Check(Arguments...))
		{
			return ErrorValue;
		}
	}

	using TConcreteExtern = typename Internal::TConcreteExtern<TDefinition, sizeof...(Arguments)>;

	// Read the value type from the definition prototype. Externs don't produce tuples.
	const MIR::FExternInfo Info = DefinitionPrototype.GetInfo();
	MIR::FType Type = Info.Type;
	checkf(!Type.AsTuple(), TEXT("An extern cannot produce a tuple."));

	// Inlining moves the extern's code into its user's expression, which may change when it runs or whether it runs at all.
	checkf(!EnumHasAnyFlags(Info.Flags, MIR::EExternFlags::Inline) || EnumHasAnyFlags(Info.Flags, MIR::EExternFlags::Pure),
		TEXT("Extern '%.*s' is Inline but not Pure."), Info.Name.Len(), Info.Name.GetData());

	// Create the concrete extern instruction prototype.
	TTypeCompatibleBytes<TConcreteExtern> ProtoStorage;
	FMemory::Memzero(ProtoStorage);

	// Copy the definition into the zeroed storage. The approach depends on whether the definition
	// type has padding bytes: types without padding can be assigned directly, while types with
	// padding must use CopyTo to write only the real members, keeping padding bytes zeroed for
	// deterministic hashing.
	TConcreteExtern& ConcreteProto = *ProtoStorage.GetTypedPtr();
	if constexpr (std::is_empty_v<TDefinition>)
	{
		// Nothing to copy.
	}
	else if constexpr (std::has_unique_object_representations_v<TDefinition>)
	{
		*static_cast<TDefinition*>(&ConcreteProto) = DefinitionPrototype;
	}
	else
	{
		static_assert(CExternHasCopyTo<TDefinition>, "This extern definition type has padding bytes and must implement 'void CopyTo(T& Other) const' to ensure deterministic hashing. CopyTo must copy each member individually into Other.");
		DefinitionPrototype.CopyTo(static_cast<TDefinition&>(ConcreteProto));
	}

	// Copy over all the provided arguments
	int32 Index = 0;
	((ConcreteProto.Arguments[Index++] = Arguments), ...);

	// Setup the base extern instruction members
	MIR::FExtern& Proto = ConcreteProto;
	Proto.Kind = VK_Extern;
	Proto.Type = Type;
	Proto.Impl = &Internal::TConcreteExternInterface<TDefinition, sizeof...(Arguments)>::Instance;

	return EmitPrototype_Internal(Proto);
}

} // namespace MIR

#undef UE_API

#endif // #if WITH_EDITOR

