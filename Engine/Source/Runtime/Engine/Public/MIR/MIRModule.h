// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MIR/MIRValues.h"
#include "MIR/MIRUserData.h"
#include "Math/NumericLimits.h"
#include "Misc/MemStack.h"

#if WITH_EDITOR

namespace MIR {

// The frontend a module is built for. MIR does not know how the frontend represents its source graph, so it asks the
// frontend about the sources of values and notifies it of events frontends may want to record. Optional: MIR works the
// same without one bound, attributing analysis errors to no source and mentioning inputs by an empty name.
struct IFrontend
{
	virtual ~IFrontend() = default;

	// Returns the source Value was first emitted from, null if unknown.
	virtual const FValueSource* FindSource(const FValue* Value) const { return nullptr; }

	// Returns the display name of the input identified by the frontend tag Input (see FValueRef::Input), read while
	// Source was the current source, empty if unknown.
	virtual FString GetInputName(const FValueSource* Source, const void* Input) const { return {}; }

	// Value was emitted, new or reused, while Source was the current source (see FEmitter::GetCurrentSource()).
	virtual void OnValueEmitted(const FValue* Value, const FValueSource* Source) {}

	// Operator() returned the splat wrapper VectorResult around the scalar operator ScalarResult that does the work: it may
	// rewrite Op(A, B) over splat operands into Cast(Op(A[0], B[0])).
	virtual void OnOperatorScalarized(const FValue* VectorResult, const FValue* ScalarResult) {}

	// The analysis allocated Uniform in the uniform buffer, at the given component offset (in bits for booleans, which
	// are bit packed).
	virtual void OnUniformParameterAllocated(const FPrimitiveUniform* Uniform, int32 ComponentOffset, FPrimitive Primitive) {}
};

// This class represents the intermediate representation (IR) built by a frontend from its source graph.
// The module holds the IR value graph organized in entry points, the errors found while building and
// analyzing it, and sidecar user data frontends attach to it (see UserData()). The IR graph must be
// translated into a target backend such as HLSL or specific Preshader opcodes for execution.
class FModule
{
public:
	// Represents an error encountered while building or analyzing the module.
	struct FError
	{
		// The frontend source this error originates from, if known. MIR does not interpret it.
		const FValueSource* Source;

		// A textual description of the error.
		FString Message;

		// Emitter-assigned diagnostic order; unindexed errors sort last.
		uint32 ReportIndex = MAX_uint32;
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

	// Adds a new entry point with specified name, stage and optionally the expected number of evaluated output values hint.
	int32 AddEntryPoint(FStringView Name, MIR::EStage Stage, int32 NumOutputsHint = 0);

	// Returns the number of procedures inthe module.
	int32 GetNumEntryPoints() const { return EntryPoints.Num(); }

	// Gets the entry point of given Index previously added with AddEntryPoint().
	FEntryPoint& GetEntryPoint(int32 Index) { return EntryPoints[Index]; }
	const FEntryPoint& GetEntryPoint(int32 Index) const { return EntryPoints[Index]; }

	// Adds a value to the module's list of all values.
	void AddValue(MIR::FValue* Value) { Values.Add(Value); }

	// Returns all the values in the module, in emission order.
	TConstArrayView<MIR::FValue*> GetValues() const { return Values; }

	// Adds an HLSL function in the module.
	void AddFunctionHLSL(const MIR::FFunctionHLSL* Function);

	// Returns the array of HLSL-defined user-functions in the module.
	TConstArrayView<const MIR::FFunctionHLSL*> GetFunctionHLSLs() const { return FunctionHLSLs; };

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
	void AddError(const FValueSource* Source, FString Message, uint32 ReportIndex = MAX_uint32);

	// Returns the internal memory allocator backing all module-owned allocations.
	FMemStackBase& GetAllocator() { return Allocator; }

private:
	// The chunk allocator used to contain child allocations (e.g., values, interned strings, etc)
	FMemStackBase Allocator;

	// Sidecar storage for feature-specific data attached to this module (see GetUserData()).
	FUserData MyUserData;

	// Array of all the IR values contained in this module.
	TArray<MIR::FValue*> Values;

	// Array of entry points in this module.
	TArray<FEntryPoint> EntryPoints;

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

	// Array of HLSL-defined user-functions in the module.
	TArray<const MIR::FFunctionHLSL*> FunctionHLSLs;

	// List of compilation errors.
	TArray<FError> Errors;
};

} // namespace MIR

#endif // #if WITH_EDITOR
