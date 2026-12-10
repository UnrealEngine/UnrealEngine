// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_EDITOR

#include "MIR/MIRCommon.h"
#include "MIR/MIRTypes.h"
#include "MIR/MIRUniforms.h"

#define UE_API MATERIALBUILD_API

namespace MIR {

// Selects which value to generate from an extern, either the undifferentiated original value or any screen-space partial differential.
enum class EExternDifferential
{
	None,			// Undifferentiated original value
	ScreenSpaceX,	// Screen-space partial differential along the X axis
	ScreenSpaceY,	// Screen-space partial differential along the Y axis
	MAX,
};

// Collection of state passed to an extern during IR graph analysis.
struct FExternAnalysisContext
{
	// The module being analyzed. Frontends typically reach the data they attached to it through it (see FModule::UserData()).
	MIR::FModule* Module{};

	// Reference to the translation-lifetime UserData container in the Builder (same as FEmitter::BuildUserData()).
	MIR::FUserData* BuildUserData{};

	// For internal use only. Pointer to the extern instruction being analyzed.
	FExtern* Extern_Internal{};

	// For internal use only. The analysis running.
	Internal::FModuleAnalyzer* Analyzer_Internal{};

	// Returns the uniform table of the entry point analyzing the extern, the one the uniforms the extern reads are in.
	UE_API FUniformTableId GetUniformTable() const;

	// Makes Output an output of its entry point, which must not be analyzed yet. Use this to enable an output that starts
	// dead (see ERootOutputLiveness) once a value of a later stage needs it. Entry points are analyzed in reverse stage
	// order, so a later stage can mark vertex stage outputs live.
	UE_API void MarkLive(FRootOutput* Output);

	// Marks a vertex interpolator page as occupied, so that no vertex interpolator is allocated in it. Vertex interpolators
	// are allocated once every later stage is analyzed.
	UE_API void ReserveVertexInterpolatorPage(int32 PageIndex);

	// Adds the given graph properties to the analyzed extern instruction in every entry point. Use this to declare
	// intrinsic properties of the extern that hold regardless of which entry point reaches it.
	UE_API void AddGraphProperties(MIR::EGraphProperties GraphProperties);

	// MIR_TODO: find a better way for an extern to declare the uniforms it reads than through its analysis context.
	// Declares a new uniform the extern reads, in the uniform table of the entry point analyzing it.
	UE_API FPrimitiveUniformId PrimitiveUniform(FType Type);
	UE_API FTextureUniformId TextureUniform(FType Type);

	// Marks a uniform another extern declared as read by this extern too.
	//  Reading a uniform of another table than the one of the entry point analyzing the extern is an error.
	UE_API void ReadUniform(FPrimitiveUniformId Uniform);
	UE_API void ReadUniform(FTextureUniformId Uniform);

	// Returns one of the extern's value arguments.
	UE_API MIR::FValue* GetArgument(int32 Index) const;

	// Returns the number of extern'd arguments.
	UE_API int32 GetNumArguments() const;

	// Utility function that checks whether the given Stage is within an allowed stages mask.
	// If not, it adds an error to the module, using DebugName for reference.
	UE_API bool CheckStage(EStage Stage, EStageMask AllowedStages, const TCHAR* DebugName);

	// Reports an error attributed to the source expression that produced the extern being analyzed.
	UE_API void Error(FString Message);

	// Reports an error using a printf-like format string, attributed to the source expression that
	// produced the extern being analyzed.
	template <typename... TArgs>
	void Errorf(UE::Core::TCheckedFormatString<FString::FmtCharType, TArgs...> Format, TArgs... Args)
	{
		Error(FString::Printf(Format, Args...));
	}
};

// Collection of state passed to an extern before its arguments are traversed by analysis.
struct FExternPreAnalysisContext : FExternAnalysisContext
{
	// Sets one of the extern's value arguments.
	UE_API void SetArgument(int32 Index, MIR::FValue* Value);
};

// Set of user-provided flags used by extern instructions.
enum class EExternFlags : uint8
{
	None = 0,

	// Hint the IR-to-shader-code translator that any generated code does not need to get
	// its own temporary and can be inlined as a subexpression of another expression.
	// For instance, by turning this flag on, the generator can nest "MyFunc()" inside the + operator call as in
	//
	//     float Result = SomeOtherValue + MyFunc();
	//
	// instead of evaluating MyFunc() into its own temporary as in
	//
	//     float _14 = MyFunc();
	//     float Result = SomeOtherValue + _14;
	//
	// Note: This is only a hint for readability. Also, the translator will only inline the expression if it has
	//       only one user, meaning it is not shared computation used by more than one other instruction.
	// Requires Pure, as inlining may change when the code runs (checked when the extern is emitted).
	Inline = 1 << 0,


	// A stronger condition than Inline. The generated code must be inlined at every use site, even when the extern has
	// more than one user. Required when MIR cannot describe the value well enough to declare a local for it.
	// Unlike Inline, this is a correctness requirement rather than a readability hint.
	ForceInline = 1 << 1,

	// This extern does not support analytical screen-space partial differential. Any attempt to evaluate its
	// differential will result in a translation error generated by the Emitter.
	NoDifferentials = 1 << 2,

	//
	ZeroDifferentials = 1 << 3,

	// This extern is a verbatim passthrough of its first value argument: its analytical screen-space partial
	// differential is the analytical differential of that argument.  Useful for marker/wrapper externs (e.g.
	// PotentiallyManipulatedTexCoord) whose ToHLSL just re-emits arg 0.
	PassthroughDifferentials = 1 << 4,

	// No effect other than computing its value from its arguments: identical emissions are shared and may run anywhere
	// their arguments are available, e.g. hoisted out of a loop. An effect harmless wherever and however often it runs
	// counts as none (e.g. texture streaming markup, a virtual texture page request). Without this flag, e.g. a discard,
	// each emission runs where it is emitted.
	Pure = 1 << 5,

	// This extern reads screen-space derivatives in its generated code (e.g. to select a mip level), which are undefined
	// in a loop with an exit condition.
	UsesScreenSpaceDerivatives = 1 << 6,
};

ENUM_CLASS_FLAGS(EExternFlags);

// Controls an extern's output precision when no explicit precision was requested.
enum class EExternOutputPrecision : uint8
{
	Inherit,
	Half,
	Full,
};

// For convenience, this const array view of const MIR values is intended to represent the
// IR value arguments passed to an Extern instruction.
using FExternArgs = TConstArrayView<const FValue*>;

// Collection of data specific to an Extern instruction.
struct FExternInfo
{
	// This extern's user-friendly name, shown in debug representations of a MIR graph.
	FStringView Name = TEXTVIEW("Unknown");

	// The type of the value this extern evaluates.
	MIR::FType Type;

	// The type of the screen-space partial differential of the value this extern evaluates.
	// Note: If this is not provided (meaning it is the default Poison type), the emitter will reuse `Type`
	//       instead, unless `Flags` specifies that this extern supports no differential.
	MIR::FType DifferentialType;

	// A collection of flags that describe some of this extern's behavior.
	EExternFlags Flags{};

	// Number of texture samplers this extern consumes.
	int32 EstimatedTextureSamples = 0;

	// Inherit uses the normal operand-driven rules; Half and Full isolate the output from operand precision.
	EExternOutputPrecision OutputPrecision = EExternOutputPrecision::Inherit;

	// Bit i marks argument i as a texture coordinate or derivative for full-precision coordinate propagation.
	uint32 TextureCoordinateArgumentMask = 0;

	// The graph properties this extern declares for itself in every entry point, see FExternAnalysisContext::AddGraphProperties().
	EGraphProperties GraphProperties = EGraphProperties::None;
};

// This concept represents the static interface of a user-specified extern instruction definition.
// In traditional C++, this concept maps to the following interface:
//
// struct FMyExtern
// {
//     // Required. Returns a description of this extern. See `FExternInfo` for more info.
//     MIR::FExternInfo GetInfo() const;
//
//     // Optional. Invoked by the MIR module builder when this instruction is found to be
//     // necessary and needs to perform semantic analysis. The builder guarantees the
//     // following properties:
//     //  - This method is invoked at most once.
//     //  - This method is invoked only after all its dependencies (meaning this extern's arguments)
//     //    have been analyzed successfully.
//     //  - When this method is invoked, MIR graph properties have already been propagated
//     //    (see MIR::EGraphProperties for more info).
//     // If your extern needs to perform validation or generate side-effect data, for example
//     // by writing the frontend data attached to the Module (see FModule::UserData()), this is the method
//     // to put your logic in.
//     // If you detect any invalid usage, report errors with FExternAnalysisContext::Error().
//     void Analyze(FExternAnalysisContext& Context);
//
//     // Optional. Invoked once before the extern's arguments are traversed.
//     // This can canonicalize or otherwise replace arguments through Context.SetArgument().
//     void PreAnalyze(FExternPreAnalysisContext& Context);
//
//     // Optional. This method is invoked immediately after `Analyze`. The difference with `Analyze` is that
//     // this method is invoked once for each shader stage (vertex, pixel, compute) this extern instruction
//     // is proven to be evaluated in.
//     // If this method is not invoked for a particular stage, it means that the IR module builder could not
//     // find a case where this instruction is actually necessary to compute a needed value in that stage.
//     void AnalyzeInStage(FExternAnalysisContext& Context, EStage Stage);
//
//     // Required. This method is invoked by the IR-to-HLSL translator to translate this extern instruction
//     // into HLSL.
//     // Example: `Printer << TEXTVIEW("Example(") << Printer.Arg(0) << TEXTVIEW(")")`
//     // For more information see `FExternPrinterHLSL`.
//     // Note: `Printer.Differential` specifies whether the original value or any analytical screen-space partial
//     //       differential is being generated.
//     // Important: You should not insert any validation or analysis code into this method, as it should
//     //            have all been performed in the `AnalyzeXXX` methods above. This method should contain
//     //            simple and straightforward string chunk emission logic through the provided Printer.
//     void ToHLSL(FExternPrinterHLSL& Printer) const;
//
//     // Optional. Invoked by MIR debug printers to display the parameters in your specific extern definition.
//     // In doing so, please use the "Property1=value, Property2=value" syntax for consistency with non-extern
//     // MIR instruction formatting.
//     //
//     // For instance, if your extern definition struct has `const TCHAR* ID` and a `uint32 Num` fields, you
//     // should display them as
//     //
//     //    ID="Foo", Num=42
//     //
//     void EmitDebugInfo(FString& Out) const;
// };
//
// Your extern definition must be trivially destructible and copyable. In other words, once constructed,
// it must behave as inert Plain Old Data. This requirement comes from MIR itself: all MIR nodes follow this design,
// as their bit pattern fully identifies them and their bit pattern is automatically made unique by the emitter.
// If you need non-trivial data to be created, referenced, or destroyed, use an external manager to handle
// its creation and lifetime.
//
// Note: Optional methods are not required to be defined. Not defining them is equivalent to defining them
//       and leaving their implementation empty.
//
// For reference, here is a minimal extern definition example:
//
//     enum class EColorConversionExtern
//     {
//         HSV,
//         ... /* other modes */
//     };
//
//     struct FColorConversionExtern
//     {
//         EColorConversionExtern Mode;
//
//         MIR::FExternInfo GetInfo() const
//         {
//             return
//                 {
//                     .Name = TEXT("ColorConversionExtern"),
//                     .Type = MIR::FType::MakeFloatVector(4),
//                     .Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::Pure,
//                 };
//         }
//
//         void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
//         {
//             switch (Mode)
//             {
//                 case EColorConversionExtern::HSV: Printer << TEXTVIEW("RgbToHsv"); break;
//                 ... /* other modes */
//             }
//             Printer << MIR::ExternTag_DD << TEXT('(') << Printer.Arg(0) << TEXT(')'); // ex: "RgbToHsvDDX(<arg0>)"
//         }
//
//         void EmitDebugInfo(FString& Out) const
//         {
//             Out.Append(TEXTVIEW("Mode="));
//             switch (Mode)
//             {
//                 case EColorConversionExtern::HSV: Out.Append(TEXTVIEW("ToHSV")); break;
//                 ... /* other modes */
//             }
//         }
//
//         // Optional. If your definition struct does not satisfy std::has_unique_object_representations_v,
//         // you must implement CopyTo to copy each member individually into Other. The emitter writes
//         // your definition into a zero-initialized buffer via CopyTo so that padding bytes stay zero,
//         // ensuring deterministic hashing. Note: the trait is also false for structs containing floats
//         // (due to +0/-0 and NaN aliasing), even if they have no padding — C++ does not offer a trait
//         // to detect padding alone, so this is the best we can do. In that case CopyTo is still
//         // required but is a straightforward member-by-member copy.
//         void CopyTo(FColorConversionExtern& Other) const
//         {
//             Other.Mode = Mode;
//         }
//     };
//
template <typename T>
concept CExternDefinition = requires(const T& Self, FExternPrinterHLSL& Printer)
{
	requires std::is_trivially_destructible_v<T>;
	requires std::is_trivially_copy_constructible_v<T>;
	requires std::is_trivially_copy_assignable_v<T>;
	{ Self.GetInfo() } -> std::same_as<MIR::FExternInfo>;
	{ Self.ToHLSL(Printer) } -> std::same_as<void>;
};

// Detected by FEmitter::Extern to select the padding-safe copy path.
template <typename T>
concept CExternHasCopyTo = requires(const T& Self, T& Other)
{
	{ Self.CopyTo(Other) } -> std::same_as<void>;
};

// See CExternDefinition
template<typename T>
concept CExternHasAnalyze = requires(T& Self, FExternAnalysisContext& Context)
{
	{ Self.Analyze(Context) } -> std::same_as<void>;
};

// See CExternDefinition
template<typename T>
concept CExternHasPreAnalyze = requires(T& Self, FExternPreAnalysisContext& Context)
{
	{ Self.PreAnalyze(Context) } -> std::same_as<void>;
};

// See CExternDefinition
template<typename T>
concept CExternHasAnalyzeInStage = requires(T& Self, FExternAnalysisContext& Context, EStage Stage)
{
	{ Self.AnalyzeInStage(Context, Stage) } -> std::same_as<void>;
};

// See CExternDefinition
template<typename T>
concept CExternHasEmitDebugInfo = requires(const T& Self, FString& Out)
{
	{ Self.EmitDebugInfo(Out) } -> std::same_as<void>;
};

// Enumeration of types of a ExternSimpleHLSL instance. This enumeration is only 1 byte long, keeping the
// instances of FExternSimpleHLSL intentionally compact.
enum class EExternSimpleType : uint8
{
	Bool1,
	Bool2,
	Bool3,
	Bool4,

	Int1,
	Int2,
	Int3,
	Int4,
	Int3x3,
	Int4x4,

	Float1,
	Float2,
	Float3,
	Float4,
	Float3x3,
	Float4x4,

	Double1,
	Double2,
	Double3,
	Double4,
	Double3x3,
	Double4x4,
};

// This simple extern definition covers the vast majority of use cases when you would like to implement
// our extern as a static HLSL snippet, without any domain, shader frequency, etc restriction and with
// analytical partial differential evaluating to zero. Example usage:
//
//     Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("RGBToHSV($0)") }, RGBValue);
//
// Important: The snippet is assumed to have no side effects (see EExternFlags::Pure). Use a custom extern
//            definition for code that writes state.
struct FExternSimpleHLSL
{
	// Snippet of inlined HLSL for the non differential case.
	const TCHAR* CodeHLSL;

	// Type of the expression generated by CodeHLSL.
	EExternSimpleType Type;

	// Number of texture samplers the snippet consumes.
	int32 EstimatedTextureSamples;

	FExternSimpleHLSL(EExternSimpleType Type, const TCHAR* CodeHLSL, int32 EstimatedTextureSamples = 0)
	: CodeHLSL{ CodeHLSL }
	, Type{ Type }
	, EstimatedTextureSamples{ EstimatedTextureSamples }
	{}

	// Implementation of the CExternDefinition concept.
	UE_API MIR::FExternInfo GetInfo() const;
	UE_API void ToHLSL(MIR::FExternPrinterHLSL& Printer) const;
	UE_API void EmitDebugInfo(FString& Out) const;
	UE_API void CopyTo(FExternSimpleHLSL& Other) const;
};

// You can << the ExternTag_DD tag to automatically print "DDX" or "DDY" if the printer `Differential`
// is `ScreenSpaceX` or `ScreenSpaceY` respectively. If the original value is being printed, the tag prints nothing.
// This tag is useful when you want to refer to some HLSL identifier that has overloads with a "DDX" or "DDY" suffix.
enum EExternTag_DD { ExternTag_DD };

// Convenience tag to wrap a static string chunk that is only emitted when the translator is currently
// generating the extern partial differential. Otherwise it is omitted.
struct FExternTag_IfDifferential
{
	FStringView Chunk;
};

// This tag resolves to the string "Prev" when the translator is generating code for the previous frame.
enum EExternTag_Prev { ExternTag_Prev };

// A utility struct used to emit HLSL chunks.
// An instance of this struct is prepared by the IR-to-HLSL translator and passed to the individual externs that need
// lowering to their `ToHLSL()` methods.
// When lowering HLSL, make sure you check what needs to be emitted through the `Differential` field, either the original
// value or some partial differential (if supported).
struct FExternPrinterHLSL
{
	// The string buffer we are printing HLSL to.
	FString& Buffer;

	// The module being lowered, for reading module-wide results that analysis finalized.
	const MIR::FModule* Module{};

	// Whether the translator requested the original value or any screen-space partial differential.
	EExternDifferential Differential;

	// What shader stage we are currently emitting for.
	MIR::EStage Stage;

	// Whether we are emitting for the vertex stage and calculating the previous-frame value.
	bool bIsPreviousFrame;

	// Array of MIR::FValue arguments that this instruction uses. Use Arg() or the "$X" tag to refer to them.
	FExternArgs Arguments;

	// Internal. Callback set by the IR-to-HLSL translator and called when a value argument needs to be lowered to HLSL,
	// and its user data. Do not alter these.
	void (*LowerValueFunction)(const FValue* Value, void* UserData) = {};
	void (*LowerPrimitiveUniformFunction)(FPrimitiveUniformId Uniform, void* UserData) = {};
	void (*LowerTextureUniformFunction)(FTextureUniformId Uniform, void* UserData) = {};
	void* LowerValueUserData = {};

	// Internal state used by the argument-list helpers (BeginArgs/ListSeparator/EndArgs). See those tags for usage.
	bool bFirstListItem = false;

	// The uniform table of the entry point being printed, the one the uniforms the extern reads are in.
	FUniformTableId UniformTable;

	// Whether or not we are printing the regular value or its differential.
	bool IsNotDifferential() const { return Differential == EExternDifferential::None; }
	bool IsDifferential() const { return Differential != EExternDifferential::None; }

	// Returns the value argument with the specified `Index`. Index must be valid.
	const MIR::FValue* Arg(int32 Index) const
	{
		return Arguments[Index];
	}

	FExternPrinterHLSL& operator<<(TCHAR Char)
	{
		Buffer.AppendChar(Char);
		return *this;
	}

	FExternPrinterHLSL& operator<<(int32 Value)
	{
		Buffer.AppendInt(Value);
		return *this;
	}

	FExternPrinterHLSL& operator<<(uint32 Value)
	{
		Buffer.Appendf(TEXT("%u"), Value);
		return *this;
	}

	FExternPrinterHLSL& operator<<(float Value)
	{
		Buffer.Appendf(TEXT("%f"), Value);
		return *this;
	}

	FExternPrinterHLSL& operator<<(EExternTag_Prev)
	{
		if (bIsPreviousFrame)
		{
			Buffer.Append(TEXTVIEW("Prev"));
		}
		return *this;
	}

	FExternPrinterHLSL& operator<<(EExternTag_DD)
	{
		if (Differential == EExternDifferential::ScreenSpaceX)
		{
			Buffer.Append(TEXTVIEW("DDX"));
		}
		else if (Differential == EExternDifferential::ScreenSpaceY)
		{
			Buffer.Append(TEXTVIEW("DDY"));
		}
		return *this;
	}

	FExternPrinterHLSL& operator<<(FExternTag_IfDifferential Tag)
	{
		if (Differential != EExternDifferential::None)
		{
			Buffer.Append(Tag.Chunk);
		}
		return *this;
	}

	FExternPrinterHLSL& operator<<(PrintTokens::EBeginArgs)
	{
		Buffer.AppendChar(TEXT('('));
		bFirstListItem = true;
		return *this;
	}

	FExternPrinterHLSL& operator<<(PrintTokens::EEndArgs)
	{
		Buffer.AppendChar(TEXT(')'));
		return *this;
	}

	FExternPrinterHLSL& operator<<(PrintTokens::EListSeparator)
	{
		if (!bFirstListItem)
		{
			Buffer.Append(TEXTVIEW(", "));
		}
		bFirstListItem = false;
		return *this;
	}

	// Prints the read of a primitive uniform.
	FExternPrinterHLSL& operator<<(FPrimitiveUniformId Uniform)
	{
		checkf(LowerPrimitiveUniformFunction, TEXT("No HLSL generator was provided to this printer instance."));
		LowerPrimitiveUniformFunction(Uniform, LowerValueUserData);
		return *this;
	}

	// Prints a texture uniform of a built-in type. An extern prints what a texture of a user type is made of itself.
	FExternPrinterHLSL& operator<<(FTextureUniformId Uniform)
	{
		checkf(LowerTextureUniformFunction, TEXT("No HLSL generator was provided to this printer instance."));
		LowerTextureUniformFunction(Uniform, LowerValueUserData);
		return *this;
	}

	FExternPrinterHLSL& operator<<(const MIR::FValue* Value)
	{
		checkf(LowerValueFunction, TEXT("No HLSL generator was provided to this printer instance."));
		LowerValueFunction(Value, LowerValueUserData);
		return *this;
	}

	FExternPrinterHLSL& operator<<(FStringView String)
	{
		return operator<<(String.GetData());
	}

	UE_API FExternPrinterHLSL& operator<<(const TCHAR* String);

	template <typename... Types>
	FExternPrinterHLSL& Appendf(UE::Core::TCheckedFormatString<TCHAR, Types...> Fmt, Types... Args)
	{
		Buffer.Appendf(Fmt, Args...);
		return *this;
	}
};

} // namespace MIR

#undef UE_API

#endif // WITH_EDITOR
