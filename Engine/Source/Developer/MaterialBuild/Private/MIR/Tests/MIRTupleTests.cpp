// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "MIR/MIREmitter.h"
#include "MIR/MIRExtern.h"
#include "MIR/MIRModule.h"
#include "MIR/Tests/MIRTestUtils.h"
#include "MIR/MIRValues.h"
#include "Misc/ScopeExit.h"
#include "Shader/Preshader2.h"
#include "Misc/MemStack.h"

// Tuples in the MIR core, with the core emitter only: types, values and emitter folding, and how the analysis handles
// them: liveness, precision and preshaders.
namespace UE::MIRTupleTests
{

using namespace UE::MIRTests;
using MIR::FType;
using MIR::FValueRef;

static constexpr EShaderPlatform TestShaderPlatform = SP_PCD3D_SM6;

// Returns a type nesting tuples and aggregates six levels deep, with 18 leaf components:
//
//   tuple<float2, tuple<Inner, float3, Inner>>            Inner = tuple<float, Top, float2>
//   Top { float2 TopU; Mid TopM; }                         Mid = { Deep MidA; float MidW; Deep MidB; }
//   Deep { float DeepX; float3 DeepY; }
static FType MakeTreeType(MIR::FEmitter& Em)
{
	static MIR::FAggregateAttribute DeepAttributes[] = {
		{ .Name = FName("DeepX"), .Type = FType::MakeFloatScalar() },
		{ .Name = FName("DeepY"), .Type = FType::MakeFloatVector(3) },
	};
	static const MIR::FAggregate Deep = MIR::FAggregate::Declare(FName("TreeTestDeep"), DeepAttributes);

	static MIR::FAggregateAttribute MidAttributes[] = {
		{ .Name = FName("MidA"), .Type = FType::MakeAggregate(&Deep) },
		{ .Name = FName("MidW"), .Type = FType::MakeFloatScalar() },
		{ .Name = FName("MidB"), .Type = FType::MakeAggregate(&Deep) },
	};
	static const MIR::FAggregate Mid = MIR::FAggregate::Declare(FName("TreeTestMid"), MidAttributes);

	static MIR::FAggregateAttribute TopAttributes[] = {
		{ .Name = FName("TopU"), .Type = FType::MakeFloatVector(2) },
		{ .Name = FName("TopM"), .Type = FType::MakeAggregate(&Mid) },
	};
	static const MIR::FAggregate Top = MIR::FAggregate::Declare(FName("TreeTestTop"), TopAttributes);

	const FType InnerElements[] = { FType::MakeFloatScalar(), FType::MakeAggregate(&Top), FType::MakeFloatVector(2) };
	const FType Inner = Em.TupleType(InnerElements);
	const FType MiddleElements[] = { Inner, FType::MakeFloatVector(3), Inner };
	const FType RootElements[] = { FType::MakeFloatVector(2), Em.TupleType(MiddleElements) };
	return Em.TupleType(RootElements);
}

// Number of leaf components of the type MakeTreeType returns, and some of them: the two float leaf components the loop
// test chains, and the DeepY attribute of the deepest aggregate of the second inner tuple.
static constexpr int32 NumTreeLeafComponents = 18;
static constexpr int32 TreeLeafComponentFirstDeepX = 3;
static constexpr int32 TreeLeafComponentLastDeepX = 15;
static constexpr int32 TreeLeafComponentLastDeepY = 16;

// Builds a value of the given type whose leaf components come from MakeLeafComponent, called with the index and type of
// each leaf component. FirstLeafComponent is the index of the first leaf component of the value in the outermost one.
static FValueRef BuildTreeValue(MIR::FEmitter& Em, FType Type, int32 FirstLeafComponent, TFunctionRef<FValueRef(int32, FType)> MakeLeafComponent)
{
	if (!Type.IsCompound())
	{
		return MakeLeafComponent(FirstLeafComponent, Type);
	}

	TArray<FValueRef> Components;
	for (int32 Index = 0; Index < Type.GetNumComponents(); ++Index)
	{
		Components.Add(BuildTreeValue(Em, Type.GetComponentType(Index), FirstLeafComponent + Type.GetFirstLeafComponentIn(Index), MakeLeafComponent));
	}
	return Type.AsAggregate() ? Em.Aggregate(Type.AsAggregate(), {}, Components) : Em.Tuple(Components);
}

// Reads the leaf component at LeafComponentIndex out of a value, subscripting down the tuples and aggregates holding it.
static FValueRef ReadTreeLeafComponent(MIR::FEmitter& Em, FValueRef Value, int32 LeafComponentIndex)
{
	while (Value && Value->Type.IsCompound())
	{
		const FType Type = Value->Type;
		int32 Component = 0;
		while (LeafComponentIndex >= Type.GetFirstLeafComponentIn(Component) + Type.GetNumLeafComponentsIn(Component))
		{
			++Component;
		}
		LeafComponentIndex -= Type.GetFirstLeafComponentIn(Component);
		Value = Em.Subscript(Value, Component);
	}
	return Value;
}

// Returns whether any leaf component of Value is live in the given entry point.
static bool IsLiveInEntryPoint(const MIR::FValue* Value, int32 EntryPointIndex)
{
	return Value->IsAnyLeafComponentLive(0, Value->Type.GetNumLeafComponents(), EntryPointIndex);
}

// Returns whether exactly the given leaf components of Value are live in the given entry point.
static bool AreExactlyLeafComponentsLiveInEntryPoint(const MIR::FValue* Value, TConstArrayView<int32> LeafComponents, int32 EntryPointIndex)
{
	for (int32 LeafComponent = 0; LeafComponent < Value->Type.GetNumLeafComponents(); ++LeafComponent)
	{
		if (Value->IsAnyLeafComponentLive(LeafComponent, 1, EntryPointIndex) != LeafComponents.Contains(LeafComponent))
		{
			return false;
		}
	}
	return true;
}

// Returns whether exactly the given leaf components of Value are live in each entry point where it is live, which must
// be at least one.
static bool AreExactlyLeafComponentsLive(const MIR::FModule& Module, const MIR::FValue* Value, TConstArrayView<int32> LeafComponents)
{
	bool bIsLive = false;
	for (int32 EntryPointIndex = 0; EntryPointIndex < Module.GetNumEntryPoints(); ++EntryPointIndex)
	{
		if (!IsLiveInEntryPoint(Value, EntryPointIndex))
		{
			continue;
		}
		bIsLive = true;
		if (!AreExactlyLeafComponentsLiveInEntryPoint(Value, LeafComponents, EntryPointIndex))
		{
			return false;
		}
	}
	return bIsLive;
}

} // namespace UE::MIRTupleTests

// Tuple types and values: deduplication, subscripts, type queries, common types, casts and branch folding.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleEmitterTest, "System.Engine.MIR.Tuple.Emitter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleEmitterTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	FMemMark MemMark{ FMemStack::Get() };
	MIR::FModule Module;
	FTestErrorCollector Frontend;
	FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ false };
	const FDynamicValues Values{ Em, Em.TestInput() };

	// Tuple types are recorded once per element list, in order.
	const FType Float3Float2[] = { Float(3), Float(2) };
	const FType Float2Float3[] = { Float(2), Float(3) };
	const FType Float3Only[] = { Float(3) };
	const FType TupleType = Em.TupleType(Float3Float2);
	TestTrue(TEXT("Equal element lists share the tuple type"), Em.TupleType(Float3Float2) == TupleType);
	TestTrue(TEXT("Equal element lists share the tuple descriptor"), Em.TupleType(Float3Float2).AsTuple() == TupleType.AsTuple());
	TestTrue(TEXT("Element order distinguishes tuple types"), Em.TupleType(Float2Float3) != TupleType);
	TestTrue(TEXT("Arity distinguishes tuple types"), Em.TupleType(Float3Only) != TupleType);
	TestEqual(TEXT("Tuple spelling"), TupleType.GetSpelling(), FString(TEXT("tuple<float3, float2>")));

	// Type queries.
	TestTrue(TEXT("Tuple is compound"), TupleType.IsCompound());
	TestFalse(TEXT("Tuple is not primitive"), TupleType.IsPrimitive());
	TestTrue(TEXT("Tuple is storable"), TupleType.IsStorable());
	TestEqual(TEXT("Tuple component count is its arity"), TupleType.GetNumComponents(), 2);
	TestTrue(TEXT("Primitive types are not compound"), !Float(3).IsCompound() && !Float(3).AsTuple());

	// Construction yields a deduplicated composite of the elements.
	const FValueRef Tuple = Em.Tuple(Values.B, Values.A);
	TestTrue(TEXT("Tuple has the tuple type of its elements"), Tuple && Tuple->Type == TupleType);
	TestTrue(TEXT("Tuple is a composite"), MIR::As<MIR::FComposite>(Tuple.Value) != nullptr);
	TestTrue(TEXT("Equal tuples deduplicate"), Em.Tuple(Values.B, Values.A) == Tuple);
	TestTrue(TEXT("Element order distinguishes tuples"), Em.Tuple(Values.A, Values.B) != Tuple);

	// Mixed scalar kinds and a single element.
	const FValueRef Mixed = Em.Tuple(Em.ConstantInt(7), Values.Condition, Values.A);
	TestTrue(TEXT("Mixed element kinds"), Mixed && Mixed->Type.GetSpelling() == TEXT("tuple<int, bool, float2>"));
	const FValueRef SingleElement[] = { Values.B };
	const FValueRef Single = Em.Tuple(SingleElement);
	TestTrue(TEXT("Single element tuple"), Single && Single->Type == Em.TupleType(Float3Only));
	TestTrue(TEXT("Single element tuple is not its element"), Single != Values.B);

	// The maximum number of elements.
	TArray<FValueRef> MaxElements;
	for (int32 Index = 0; Index < MIR::MaxLeafComponentsPerValue; ++Index)
	{
		MaxElements.Add(Em.ConstantInt(Index));
	}
	const FValueRef MaxTuple = Em.Tuple(MaxElements);
	TestTrue(TEXT("Tuple with the maximum number of elements"), MaxTuple.IsNotPoison() && MaxTuple->Type.GetNumComponents() == MIR::MaxLeafComponentsPerValue);
	TestTrue(TEXT("Last element of the maximum tuple"), Em.Subscript(MaxTuple, MIR::MaxLeafComponentsPerValue - 1) == MaxElements.Last());

	// Subscripts of a tuple composite yield its elements.
	TestTrue(TEXT("Subscript 0 is the first element"), Em.Subscript(Tuple, 0) == Values.B);
	TestTrue(TEXT("Subscript 1 is the second element"), Em.Subscript(Tuple, 1) == Values.A);

	// A null element makes the tuple null.
	TestFalse(TEXT("Null element yields null"), (bool)Em.Tuple(Values.A, FValueRef{}));

	// Common types are element-wise.
	const FType IntFloat[] = { FType::MakeIntScalar(), FType::MakeFloatScalar() };
	const FType Float2Float[] = { Float(2), FType::MakeFloatScalar() };
	const FType Float2Float2[] = { Float(2), Float(2) };
	TestTrue(TEXT("Common type of equal tuples"), Em.TryGetCommonType(TupleType, TupleType) == TupleType);
	TestTrue(TEXT("Common type is element-wise"), Em.TryGetCommonType(Em.TupleType(IntFloat), Em.TupleType(Float2Float)) == Em.TupleType(Float2Float));
	TestTrue(TEXT("No common type across arities"), Em.TryGetCommonType(TupleType, Em.TupleType(Float3Only)).IsPoison());
	TestTrue(TEXT("No common type with a primitive"), Em.TryGetCommonType(TupleType, Float(3)).IsPoison());
	TestTrue(TEXT("No common type with a primitive (reversed)"), Em.TryGetCommonType(Float(3), TupleType).IsPoison());

	// Casts are element-wise.
	const FValueRef Cast = Em.Cast(Em.Tuple(Em.ConstantInt(1), Values.Condition), Em.TupleType(Float2Float2));
	TestTrue(TEXT("Cast yields the target tuple type"), Cast.IsNotPoison() && Cast->Type == Em.TupleType(Float2Float2));
	TestTrue(TEXT("Cast element 0 is float2"), Em.Subscript(Cast, 0)->Type == Float(2));
	TestTrue(TEXT("Cast element 1 is float2"), Em.Subscript(Cast, 1)->Type == Float(2));
	TestTrue(TEXT("Cast to the same type is a no-op"), Em.Cast(Tuple, TupleType) == Tuple);

	// Branches with a static condition pick an arm.
	const FValueRef Other = Em.Tuple(Values.D, Values.C);
	TestTrue(TEXT("Static true condition picks the true arm"), Em.Branch(Em.ConstantBool(true), Tuple, Other) == Tuple);
	TestTrue(TEXT("Static false condition picks the false arm"), Em.Branch(Em.ConstantBool(false), Tuple, Other) == Other);

	// Identical arms need no branch.
	TestTrue(TEXT("Identical arms collapse"), Em.Branch(Values.Condition, Tuple, Tuple) == Tuple);

	// Elements shared by both arms skip the branch.
	const FValueRef Shared = Em.Branch(Values.Condition, Em.Tuple(Values.B, Values.A), Em.Tuple(Values.B, Values.C));
	TestTrue(TEXT("Shared-element branch keeps the tuple type"), Shared.IsNotPoison() && Shared->Type == TupleType);
	TestTrue(TEXT("Shared element is extracted directly"), Em.Subscript(Shared, 0) == Values.B);
	TestTrue(TEXT("Differing element is branched"), Em.Subscript(Shared, 1) != Values.A && Em.Subscript(Shared, 1) != Values.C);

	// Fully differing arms keep the tuple type.
	const FValueRef Differing = Em.Branch(Values.Condition, Tuple, Other);
	TestTrue(TEXT("Differing branch keeps the tuple type"), Differing.IsNotPoison() && Differing->Type == TupleType);

	// Branches convert arms to their common tuple type.
	const FValueRef Promoted = Em.Branch(Values.Condition, Em.Tuple(Values.Condition, Em.Subscript(Values.UV, 0)), Em.Tuple(Values.A, Em.ConstantInt(3)));
	const FType Float2FloatType = Em.TupleType(Float2Float);
	TestTrue(TEXT("Branch arms are promoted to the common tuple type"), Promoted.IsNotPoison() && Promoted->Type == Float2FloatType);

	// Precision markup applies to each element, leaving the marked up tuple untouched.
	const MIR::EPrecisionFlags TupleFlags = Tuple->PrecisionFlags;
	const FValueRef Marked = Em.PrecisionCast(Tuple, MIR::EPrecisionFlags::HalfRequested);
	TestTrue(TEXT("Precision cast keeps the tuple type"), Marked.IsNotPoison() && Marked->Type == TupleType);
	TestTrue(TEXT("Precision cast is a new tuple"), Marked != Tuple && MIR::As<MIR::FComposite>(Marked.Value) != nullptr);
	TestTrue(TEXT("Precision cast marks up each element"), MIR::As<MIR::FPrecisionCast>(Em.Subscript(Marked, 0).Value) && MIR::As<MIR::FPrecisionCast>(Em.Subscript(Marked, 1).Value));
	TestTrue(TEXT("Precision cast leaves the tuple flags alone"), Tuple->PrecisionFlags == TupleFlags);

	// Tuples of constants become a tuple of per-element selects.
	const FValueRef ConstantBranch = Em.Branch(Values.Condition, Em.Tuple(Em.ConstantFloat(1.0f), Em.ConstantInt(2)), Em.Tuple(Em.ConstantFloat(3.0f), Em.ConstantInt(4)));
	const FType FloatInt[] = { FType::MakeFloatScalar(), FType::MakeIntScalar() };
	TestTrue(TEXT("Constant tuple branch keeps the tuple type"), ConstantBranch.IsNotPoison() && ConstantBranch->Type == Em.TupleType(FloatInt));
	TestTrue(TEXT("Constant tuple branch is a tuple composite"), MIR::As<MIR::FComposite>(ConstantBranch.Value) != nullptr);
	TestTrue(TEXT("Constant tuple branch element is not a branch"), !MIR::As<MIR::FBranch>(Em.Subscript(ConstantBranch, 0).Value));

	const FValueRef IntElement = Em.Cast(Em.Multiply(Em.Subscript(Values.UV, 0), Em.ConstantFloat(8.0f)), FType::MakeIntScalar());

	// A dynamic element's derivative is branched like the element.
	const FValueRef DynamicBranch = Em.Branch(Values.Condition, Em.Tuple(Values.A, IntElement), Em.Tuple(Values.C, Em.Add(IntElement, Em.ConstantInt(1))));
	const FValueRef DynamicDerivative = Em.AnalyticalPartialDerivative(Em.Subscript(DynamicBranch, 0), MIR::EDerivativeAxis::X);
	TestTrue(TEXT("Derivative of a dynamic branched tuple element"), DynamicDerivative.IsNotPoison() && DynamicDerivative->Type == Float(2) && !DynamicDerivative->IsConstant());
	const FValueRef ExpectedDerivative = Em.Branch(Values.Condition, Em.AnalyticalPartialDerivative(Values.A, MIR::EDerivativeAxis::X), Em.AnalyticalPartialDerivative(Values.C, MIR::EDerivativeAxis::X));
	TestTrue(TEXT("Derivative of a dynamic branched tuple element is the branch of the arm derivatives"), DynamicDerivative == ExpectedDerivative);

	// Through nested side effects, which are kept alive.
	const FValueRef Effect = Em.Extern<FTupleTestEffectExtern>({});
	const FValueRef WrappedTuple = Em.SideEffect(Em.Tuple(Em.SideEffect(Values.A, Effect), IntElement), Effect);
	const FValueRef WrappedDerivative = Em.AnalyticalPartialDerivative(Em.Subscript(WrappedTuple, 0), MIR::EDerivativeAxis::X);
	TestTrue(TEXT("Derivative of a tuple element through side effects"), WrappedDerivative.IsNotPoison() && MIR::As<MIR::FSideEffect>(WrappedDerivative.Value) != nullptr);

	// Select doesn't take matrices, so constant tuples with matrix elements are branched as a whole.
	const FType Float2x2 = FType::MakeFloat(2, 2);
	const FValueRef MatrixTupleBranch = Em.Branch(Values.Condition, Em.Tuple(Em.ConstantZero(Float2x2), Em.ConstantFloat(1.0f)), Em.Tuple(Em.ConstantOne(Float2x2), Em.ConstantFloat(2.0f)));
	const FType Float2x2Float[] = { Float2x2, FType::MakeFloatScalar() };
	TestTrue(TEXT("Constant tuple branch with a matrix element"), MatrixTupleBranch.IsNotPoison() && MatrixTupleBranch->Type == Em.TupleType(Float2x2Float));

	// Tuples hold aggregates and other tuples.
	const FValueRef StructElements[] = { Values.B, Em.Subscript(Values.UV, 0) };
	const FValueRef Struct = Em.Aggregate(GetTestAggregate(), {}, StructElements);
	const FValueRef Inner = Em.Tuple(Values.A, Values.Condition);
	const FValueRef Nested = Em.Tuple(Values.B, Inner, Struct);
	TestTrue(TEXT("Nested tuple spelling"), Nested.IsNotPoison() && Nested->Type.GetSpelling() == TEXT("tuple<float3, tuple<float2, bool>, TupleTestStruct>"));
	TestTrue(TEXT("Subscript of a nested tuple yields the inner tuple"), Em.Subscript(Nested, 1) == Inner);
	TestTrue(TEXT("Subscript of a tuple yields the aggregate"), Em.Subscript(Nested, 2) == Struct);
	TestTrue(TEXT("Nested cast is element-wise"), Em.Cast(Nested, Nested->Type) == Nested);

	// An element of a tuple held by a branched tuple is differentiated through the branch.
	const FValueRef NestedBranch = Em.Branch(Values.Condition, Em.Tuple(Em.Tuple(Values.A, IntElement), Values.B), Em.Tuple(Em.Tuple(Values.C, Em.Add(IntElement, Em.ConstantInt(1))), Values.D));
	const FValueRef NestedDerivative = Em.AnalyticalPartialDerivative(Em.Subscript(Em.Subscript(NestedBranch, 0), 0), MIR::EDerivativeAxis::X);
	TestTrue(TEXT("Derivative of a nested branched tuple element is the branch of the arm derivatives"), NestedDerivative.IsNotPoison() && NestedDerivative == ExpectedDerivative);

	// Loops iterate over tuples, including nested ones.
	const FValueRef IterationValue = Em.LoopIterationValue(Nested->Type);
	TestTrue(TEXT("Loop over a tuple"), IterationValue.IsNotPoison() && IterationValue->Type == Nested->Type);

	// An element carried by a loop has no analytical derivative, which isn't an error, like the value of a primitive loop.
	const FValueRef PrimitiveIteration = Em.LoopIterationValue(Float(3));
	TestTrue(TEXT("Derivative of a primitive loop iteration value"), !Em.AnalyticalPartialDerivative(PrimitiveIteration, MIR::EDerivativeAxis::X));
	TestTrue(TEXT("Derivative of an element of a tuple loop iteration value"), !Em.AnalyticalPartialDerivative(Em.Subscript(IterationValue, 0), MIR::EDerivativeAxis::X));
	TestTrue(*FString::Printf(TEXT("Valid tuple usage reports no error: %s"), *FString::Join(Frontend.Errors, TEXT(" | "))), Frontend.Errors.IsEmpty());
	return true;
}

// Invalid tuple usage reports errors rather than crashing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleErrorsTest, "System.Engine.MIR.Tuple.Errors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleErrorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	FMemMark MemMark{ FMemStack::Get() };
	MIR::FModule Module;
	FTestErrorCollector Frontend;
	FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ true };
	const FDynamicValues Values{ Em, Em.TestInput() };
	const FValueRef Tuple = Em.Tuple(Values.B, Values.A);

	TestTrue(TEXT("Subscript past the last element"), Em.Subscript(Tuple, 2).IsPoison());
	TestTrue(TEXT("Subscript past the last element of a branched tuple"), Em.Subscript(Em.Branch(Values.Condition, Tuple, Em.Tuple(Values.D, Values.C)), 2).IsPoison());
	TestTrue(TEXT("Void element"), Em.Tuple(Em.Extern<FTupleTestEffectExtern>({}), Values.A).IsPoison());
	TestTrue(TEXT("Loop over void"), Em.LoopIterationValue(FType::MakeVoid()).IsPoison());
	TestTrue(TEXT("Column vector element"), Em.Tuple(Em.Transpose(Values.B), Values.A).IsPoison());

	// The elements of the tuples a tuple holds count towards the maximum.
	TArray<FValueRef> TooManyElements;
	for (int32 Index = 0; Index <= MIR::MaxLeafComponentsPerValue; ++Index)
	{
		TooManyElements.Add(Em.ConstantInt(Index));
	}
	TestTrue(TEXT("Too many elements"), Em.Tuple(TooManyElements).IsPoison());
	const FValueRef HalfOfMaxTuple = Em.Tuple(MakeArrayView(TooManyElements.GetData(), MIR::MaxLeafComponentsPerValue / 2));
	TestTrue(TEXT("As many nested elements as the maximum"), Em.Tuple(HalfOfMaxTuple, HalfOfMaxTuple).IsNotPoison());
	TestTrue(TEXT("Too many nested elements"), Em.Tuple(HalfOfMaxTuple, HalfOfMaxTuple, Values.A).IsPoison());

	TestTrue(TEXT("Poison element"), Em.Tuple(Values.A, Em.Subscript(Tuple, 5)).IsPoison());

	// Texture gradients are spelled in the generated code, where tuples have no type.
	const FValueRef Texture = Em.TextureUniform(TEXT("TupleTestTexture"), GetMutableDefault<UTexture2D>(), FType::MakeTexture2D());
	TestTrue(TEXT("Primitive texture gradients"), Em.TextureSampleGrad(Texture, Values.UV, Values.A, Values.C, false, {}).IsNotPoison());
	TestTrue(TEXT("Tuple as a texture gradient"), Em.TextureSampleGrad(Texture, Values.UV, Tuple, Values.C, false, {}).IsPoison());

	const FType FloatOnly[] = { FType::MakeFloatScalar() };
	const FType FloatFloat[] = { FType::MakeFloatScalar(), FType::MakeFloatScalar() };
	TestTrue(TEXT("Cast to a tuple of another arity"), Em.Cast(Tuple, Em.TupleType(FloatOnly)).IsPoison());
	TestTrue(TEXT("Cast a tuple to a primitive"), Em.Cast(Tuple, FType::MakeFloatScalar()).IsPoison());
	TestTrue(TEXT("Cast a primitive to a tuple"), Em.Cast(Values.A, Em.TupleType(FloatFloat)).IsPoison());

	const FValueRef SingleElement[] = { Values.B };
	TestTrue(TEXT("Branch over tuples of different arities"), Em.Branch(Values.Condition, Tuple, Em.Tuple(SingleElement)).IsPoison());
	TestTrue(TEXT("Branch over a tuple and a primitive"), Em.Branch(Values.Condition, Tuple, Values.A).IsPoison());
	TestTrue(TEXT("Arithmetic on a tuple"), Em.Add(Tuple, Tuple).IsPoison());

	// Values that only accept specific types.
	TestTrue(TEXT("Select over tuples"), Em.Select(Values.Condition, Tuple, Tuple).IsPoison());
	TestTrue(TEXT("Tuple as a condition"), Em.Branch(Tuple, Values.A, Values.C).IsPoison());
	TestTrue(TEXT("Swizzle of a tuple"), Em.Swizzle(Tuple, MIR::FSwizzleMask::XY()).IsPoison());
	TestTrue(TEXT("Derivative of a tuple"), Em.PartialDerivative(Tuple, MIR::EDerivativeAxis::X).IsPoison());
	TestTrue(TEXT("Interpolated tuple"), Em.VertexInterpolator(Tuple).IsPoison());
	TestTrue(TEXT("Nop of a tuple"), Em.Nop(Tuple).IsPoison());
	TestTrue(TEXT("Default of a tuple type"), Em.ConstantDefault(Tuple->Type).IsPoison());

	// Values whose arguments are spelled in the generated code.
	MIR::FFunctionHLSLDesc Desc;
	Desc.Name = TEXTVIEW("TupleTestFunction");
	Desc.ReturnType = FType::MakeFloatScalar();
	Desc.PushInputOnlyParameter(FName("X"), FType::MakeFloatScalar());
	Desc.Code = TEXTVIEW("return X;");
	const FValueRef CallArguments[] = { Tuple };
	TestTrue(TEXT("Call with a tuple argument"), Em.Call(Em.FunctionHLSL(Desc), CallArguments).IsPoison());
	TestTrue(TEXT("Extern with a tuple argument"), Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("$0") }, Tuple).IsPoison());
	TestTrue(TEXT("The compatibility mode defers the errors to the analysis"), Frontend.Errors.IsEmpty());
	return true;
}

// Uniform tuple elements: precision markup leaves uniform and constant elements alone, and a uniform element of a branched
// tuple is differentiable even when its siblings aren't.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleUniformTest, "System.Engine.MIR.Tuple.Uniform", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleUniformTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	FTestModule Test{ TestShaderPlatform };
	Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [this](FTestEmitter& Em)
	{
		const FDynamicValues Values{ Em, Em.TestInput() };

		// Preshaders don't support the precision cast, so uniform and constant elements are left alone.
		const FValueRef Uniform = Em.NamedPrimitiveUniform(FName("TupleEmitterUniform"), Em.ConstantFloat(1.0f));
		const FValueRef MarkedMixed = Em.PrecisionCast(Em.Tuple(Uniform, Em.ConstantFloat(2.0f), Values.A), MIR::EPrecisionFlags::HalfRequested);
		TestTrue(TEXT("Precision cast leaves a uniform element alone"), Em.Subscript(MarkedMixed, 0) == Uniform);
		TestTrue(TEXT("Precision cast leaves a constant element alone"), Em.Subscript(MarkedMixed, 1)->IsConstant());
		TestTrue(TEXT("Precision cast marks up a dynamic element"), MIR::As<MIR::FPrecisionCast>(Em.Subscript(MarkedMixed, 2).Value) != nullptr);

		const FValueRef UniformA = Em.NamedPrimitiveUniform(FName("TupleDerivativeA"), Em.ConstantFloat(1.0f));
		const FValueRef UniformB = Em.NamedPrimitiveUniform(FName("TupleDerivativeB"), Em.ConstantFloat(2.0f));
		const FValueRef IntElement = Em.Cast(Em.Multiply(Em.Subscript(Values.UV, 0), Em.ConstantFloat(8.0f)), FType::MakeIntScalar());
		const FValueRef MixedBranch = Em.Branch(Values.Condition, Em.Tuple(UniformA, IntElement), Em.Tuple(UniformB, Em.Add(IntElement, Em.ConstantInt(1))));
		const FValueRef Derivative = Em.AnalyticalPartialDerivative(Em.Subscript(MixedBranch, 0), MIR::EDerivativeAxis::X);
		TestTrue(TEXT("Derivative of a branched tuple element"), Derivative.IsNotPoison() && Derivative->Type == FType::MakeFloatScalar());
	});

	// A uniform default must be a primitive. The compatibility mode defers the error to analysis, so the dead uniform
	// doesn't fail the translation.
	FTestModule CompatibilityTest{ TestShaderPlatform };
	CompatibilityTest.BuildOrError(*this, /*bCompatibilityMode*/ true, [this](FTestEmitter& Em)
	{
		TestTrue(TEXT("Uniform with a tuple default"), Em.NamedPrimitiveUniform(FName("TupleUniform"), Em.Tuple(Em.ConstantFloat(1.0f), Em.ConstantInt(2))).IsPoison());
	});
	return true;
}

// An Optional attribute set in only one arm of a branch is an error when the aggregate holding it is used, however deep
// that aggregate is in the branched value, and however the arms are made.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleOptionalAttributeBranchTest, "System.Engine.MIR.Aggregate.OptionalAttributeBranch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleOptionalAttributeBranchTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	static MIR::FAggregateAttribute OptionalAttributes[] = {
		{ .Name = FName("Value"), .Type = FType::MakeFloatScalar() },
		{ .Name = FName("Extra"), .Type = FType::MakeFloatScalar(), .Flags = MIR::EAggregateAttributeFlags::Optional },
	};
	static const MIR::FAggregate OptionalAggregate = MIR::FAggregate::Declare(FName("OptionalBranchTestStruct"), OptionalAttributes);
	static MIR::FAggregateAttribute OuterAttributes[] = {
		{ .Name = FName("Inner"), .Type = FType::MakeAggregate(&OptionalAggregate) },
		{ .Name = FName("Other"), .Type = FType::MakeFloatScalar() },
	};
	static const MIR::FAggregate OuterAggregate = MIR::FAggregate::Declare(FName("OptionalBranchTestOuterStruct"), OuterAttributes);

	// Makes the aggregate with both attributes set to Value, or with Extra left unassigned.
	auto MakeOptional = [](MIR::FEmitter& Em, FValueRef Value, bool bWithExtra)
	{
		const FValueRef Attributes[] = { Value, Value };
		return Em.Aggregate(&OptionalAggregate, {}, MakeArrayView(Attributes, bWithExtra ? 2 : 1));
	};

	// Builds a module whose output is the value MakeOutput returns, and checks whether the error is reported.
	auto RunCase = [this](const TCHAR* Name, bool bExpectError, TFunctionRef<FValueRef(MIR::FEmitter&, FValueRef, FValueRef, FValueRef)> MakeOutput,
		MIR::EStage Stage = MIR::Stage_Pixel)
	{
		FTestModule Test{ TestShaderPlatform };
		const bool bBuilt = Test.Build(/*bCompatibilityMode*/ true, [&MakeOutput, Stage](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef Outputs[] = { MakeOutput(Em, Values.Condition, Em.Subscript(Values.UV, 0), Em.Subscript(Values.UV, 1)) };
			Em.Outputs(TEXTVIEW("OptionalBranch"), Outputs, Stage);
		});
		const bool bReported = Test.HasError(TEXT("Attribute 'Extra' is set on only one branch of an If"));
		TestEqual(FString::Printf(TEXT("%s: the attribute is reported (%s)"), Name, *FString::Join(Test.Errors, TEXT("; "))), bReported, bExpectError);
		TestEqual(FString::Printf(TEXT("%s: the material translates"), Name), bBuilt, !bExpectError);
	};

	RunCase(TEXT("Aggregate held by a tuple"), true, [&MakeOptional](MIR::FEmitter& Em, FValueRef Condition, FValueRef U, FValueRef V)
	{
		const FValueRef Branch = Em.Branch(Condition, Em.Tuple(MakeOptional(Em, U, true), U), Em.Tuple(MakeOptional(Em, V, false), V));
		return Em.Subscript(Em.Subscript(Branch, 0), 1);
	});

	RunCase(TEXT("Aggregate held by an aggregate"), true, [&MakeOptional](MIR::FEmitter& Em, FValueRef Condition, FValueRef U, FValueRef V)
	{
		const FValueRef OuterWithExtra[] = { MakeOptional(Em, U, true), U };
		const FValueRef OuterWithoutExtra[] = { MakeOptional(Em, V, false), V };
		const FValueRef Branch = Em.Branch(Condition, Em.Aggregate(&OuterAggregate, {}, OuterWithExtra), Em.Aggregate(&OuterAggregate, {}, OuterWithoutExtra));
		return Em.Subscript(Em.Subscript(Branch, 0), 1);
	});

	// One arm is itself a branch, so it isn't a literal aggregate.
	RunCase(TEXT("Arm made by another branch"), true, [&MakeOptional](MIR::FEmitter& Em, FValueRef Condition, FValueRef U, FValueRef V)
	{
		const FValueRef InnerBranch = Em.Branch(Em.LessThan(V, Em.ConstantFloat(0.25f)), MakeOptional(Em, U, true), MakeOptional(Em, Em.Add(U, V), true));
		return Em.Subscript(Em.Branch(Condition, InnerBranch, MakeOptional(Em, V, false)), 1);
	});

	// Reading another attribute of the aggregate is enough.
	RunCase(TEXT("Attribute not read"), true, [&MakeOptional](MIR::FEmitter& Em, FValueRef Condition, FValueRef U, FValueRef V)
	{
		const FValueRef Branch = Em.Branch(Condition, Em.Tuple(MakeOptional(Em, U, true), U), Em.Tuple(MakeOptional(Em, V, false), V));
		return Em.Subscript(Em.Subscript(Branch, 0), 0);
	});

	// The analyzer only sees what is used.
	RunCase(TEXT("Aggregate not used"), false, [&MakeOptional](MIR::FEmitter& Em, FValueRef Condition, FValueRef U, FValueRef V)
	{
		const FValueRef Branch = Em.Branch(Condition, Em.Tuple(MakeOptional(Em, U, true), U), Em.Tuple(MakeOptional(Em, V, false), V));
		return Em.Subscript(Branch, 1);
	});

	RunCase(TEXT("Attribute set in both arms"), false, [&MakeOptional](MIR::FEmitter& Em, FValueRef Condition, FValueRef U, FValueRef V)
	{
		const FValueRef Branch = Em.Branch(Condition, Em.Tuple(MakeOptional(Em, U, true), U), Em.Tuple(MakeOptional(Em, V, true), V));
		return Em.Subscript(Em.Subscript(Branch, 0), 1);
	});

	// Makes a loop over the aggregate that leaves Extra as its initial value has it: unassigned.
	auto MakeLoopWithoutExtra = [&MakeOptional](MIR::FEmitter& Em, FValueRef U, FValueRef V)
	{
		const FValueRef Init = MakeOptional(Em, U, false);
		const FValueRef Iteration = Em.LoopIterationValue(Init->Type);
		const FValueRef NextAttributes[] = { Em.Add(Em.Subscript(Iteration, 0), V) };
		return Em.Loop(Iteration, Init, Em.ConstantInt(3), Em.Aggregate(&OptionalAggregate, Iteration, NextAttributes));
	};

	// A loop passes on what its initial value leaves unassigned.
	RunCase(TEXT("Loop without the attribute against an arm with it"), true, [&MakeOptional, &MakeLoopWithoutExtra](MIR::FEmitter& Em, FValueRef Condition, FValueRef U, FValueRef V)
	{
		return Em.Subscript(Em.Branch(Condition, MakeLoopWithoutExtra(Em, U, V), MakeOptional(Em, V, true)), 0);
	});

	RunCase(TEXT("Loop without the attribute against an arm without it"), false, [&MakeOptional, &MakeLoopWithoutExtra](MIR::FEmitter& Em, FValueRef Condition, FValueRef U, FValueRef V)
	{
		return Em.Subscript(Em.Branch(Condition, MakeLoopWithoutExtra(Em, U, V), MakeOptional(Em, V, false)), 0);
	});

	// One arm copies Extra from a loop nothing else uses, so whether it has it is unknown: no error, as it is unassigned
	// there too.
	RunCase(TEXT("Attribute copied from a value that is not analyzed"), false, [&MakeOptional, &MakeLoopWithoutExtra](MIR::FEmitter& Em, FValueRef Condition, FValueRef U, FValueRef V)
	{
		const FValueRef Attributes[] = { U };
		const FValueRef Copy = Em.Aggregate(&OptionalAggregate, MakeLoopWithoutExtra(Em, U, V), Attributes);
		return Em.Subscript(Em.Branch(Condition, Copy, MakeOptional(Em, V, false)), 0);
	});

	// An arm leaving Extra unassigned in the vertex stage only is an error there, and not in the pixel stage.
	auto MakePerStageBranch = [&MakeOptional](MIR::FEmitter& Em, FValueRef Condition, FValueRef U, FValueRef V)
	{
		const FValueRef VertexValue = MakeOptional(Em, U, false);
		const FValueRef PixelValue = MakeOptional(Em, U, true);
		const FValueRef PerStage = Em.StageSwitch(VertexValue->Type, VertexValue, PixelValue, PixelValue);
		const FValueRef Wrapped = Em.SideEffect(PerStage, Em.Extern<FTupleTestEffectExtern>({}));
		return Em.Subscript(Em.Branch(Condition, Wrapped, MakeOptional(Em, V, true)), 0);
	};
	RunCase(TEXT("Stage switch read in the pixel stage"), false, MakePerStageBranch, MIR::Stage_Pixel);
	RunCase(TEXT("Stage switch read in the vertex stage"), true, MakePerStageBranch, MIR::Stage_Vertex);

	return true;
}

// Liveness of tuple elements read through branches, side effects and stage switches: the dump of the module shows the
// elements each arm builds, which are only the ones read.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleLivenessTest, "System.Engine.MIR.Tuple.Liveness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleLivenessTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	// Both elements of a branched tuple are live.
	{
		FTestModule Test{ TestShaderPlatform };
		const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef Tuple = Em.Branch(Values.Condition, Em.Tuple(Values.B, Values.A), Em.Tuple(Values.D, Values.C));
			const FValueRef Outputs[] = { Em.Subscript(Tuple, 0), Em.Subscript(Tuple, 1) };
			Em.Outputs(TEXTVIEW("TupleFull"), Outputs);
		});

		if (bBuilt)
		{
			const FString Dump = Test.Dump();
			TestDump(*this, TEXT("Both arms build both elements"), CountMatches(Dump, TEXT("Composite \\(0: float3 %\\d+, 1: float2 %\\d+\\)")) == 2, Dump);
		}
	}

	// Only the second element is live: neither arm builds the first.
	{
		FTestModule Test{ TestShaderPlatform };
		const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef Tuple = Em.Branch(Values.Condition, Em.Tuple(Values.B, Values.A), Em.Tuple(Values.D, Values.C));
			const FValueRef Outputs[] = { Em.Subscript(Tuple, 1) };
			Em.Outputs(TEXTVIEW("TuplePartial"), Outputs);
		});

		if (bBuilt)
		{
			const FString Dump = Test.Dump();
			TestDump(*this, TEXT("Both arms build only the live element"), CountMatches(Dump, TEXT("Composite \\(1: float2 %\\d+\\)")) == 2, Dump);
			TestDump(*this, TEXT("The values only the dead element reads are not computed"), !Dump.Contains(TEXT("\"Multiply\"")) && !Dump.Contains(TEXT("\"Add\"")), Dump);
		}
	}

	// A side effect passes only the read elements of a tuple through: neither arm builds the others.
	{
		FTestModule Test{ TestShaderPlatform };
		const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef Tuple = Em.Branch(Values.Condition, Em.Tuple(Values.B, Values.A), Em.Tuple(Values.D, Values.C));
			const FValueRef Wrapped = Em.SideEffect(Tuple, Em.Extern<FTupleTestEffectExtern>({}));
			const FValueRef Outputs[] = { Em.Subscript(Wrapped, 1) };
			Em.Outputs(TEXTVIEW("TupleSideEffect"), Outputs);
		});

		if (bBuilt)
		{
			const FString Dump = Test.Dump();
			TestDump(*this, TEXT("The side effect passes the tuple through"), Dump.Contains(TEXT("= SideEffect (tuple<float3, float2> %")), Dump);
			TestDump(*this, TEXT("Both arms build only the read element"), CountMatches(Dump, TEXT("Composite \\(1: float2 %\\d+\\)")) == 2, Dump);
		}
	}

	// A side effect around a tuple stage switch passes only the read elements through.
	{
		FTestModule Test{ TestShaderPlatform };
		const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef VertexTuple = Em.Tuple(Values.B, Values.A);
			const FValueRef PixelTuple = Em.Tuple(Values.D, Values.C);
			const FValueRef PerStage = Em.StageSwitch(VertexTuple->Type, VertexTuple, PixelTuple, PixelTuple);
			const FValueRef Wrapped = Em.SideEffect(PerStage, Em.Extern<FTupleTestEffectExtern>({}));
			const FValueRef Outputs[] = { Em.Subscript(Wrapped, 0) };
			Em.Outputs(TEXTVIEW("TupleStageSideEffect"), Outputs);
		});

		if (bBuilt)
		{
			const FString Dump = Test.Dump();
			TestDump(*this, TEXT("The pixel tuple of the stage switch builds only the read element"), CountMatches(Dump, TEXT("Composite \\(0: float3 %\\d+\\) <")) == 1 && !Dump.Contains(TEXT("1: float2")), Dump);
		}
	}

	// Nested branches, a shared element, mixed scalar kinds, and a tuple used in the pixel and vertex stages.
	{
		FTestModule Test{ TestShaderPlatform };
		const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef OuterCondition = Em.LessThan(Em.Subscript(Values.UV, 1), Em.ConstantFloat(0.25f));
			const FValueRef Index = Em.Cast(Em.Multiply(Em.Subscript(Values.UV, 0), Em.ConstantFloat(8.0f)), FType::MakeIntScalar());
			const FValueRef Inner = Em.Branch(Values.Condition, Em.Tuple(Values.B, Index, Values.A), Em.Tuple(Values.D, Em.ConstantInt(1), Values.A));
			const FValueRef Outer = Em.Branch(OuterCondition, Inner, Em.Tuple(Values.B, Em.ConstantInt(2), Values.C));
			const FValueRef PixelOutputs[] = { Em.Subscript(Outer, 0), Em.Cast(Em.Subscript(Outer, 1), FType::MakeFloatScalar()), Em.Subscript(Outer, 2) };
			Em.Outputs(TEXTVIEW("TupleNested"), PixelOutputs);
			const FValueRef VertexOutputs[] = { Em.Subscript(Outer, 2) };
			Em.Outputs(TEXTVIEW("TupleNestedVertex"), VertexOutputs, MIR::Stage_Vertex);
		});

		if (bBuilt)
		{
			const FString Dump = Test.Dump();
			const int32 VertexEntryPoint = Dump.Find(TEXT("; Entry Point 1 \"Vertex\""));
			const FString PixelDump = Dump.Left(VertexEntryPoint);
			const FString VertexDump = Dump.Mid(VertexEntryPoint);
			TestDump(*this, TEXT("In the pixel stage, both arms of the outer branch build all elements"), CountMatches(PixelDump, TEXT("Composite \\(0: float3 %\\d+, 1: int [^,)]+, 2: float2 %\\d+\\)")) == 2, Dump);
			TestDump(*this, TEXT("In the pixel stage, the inner branch builds the elements its arms don't share"), CountMatches(PixelDump, TEXT("Composite \\(0: float3 %\\d+, 1: int [^,)]+\\)")) == 2, Dump);
			TestDump(*this, TEXT("In the vertex stage, both arms of the outer branch build only the element it reads"), VertexEntryPoint != INDEX_NONE && CountMatches(VertexDump, TEXT("Composite \\(2: float2 %\\d+\\)")) == 2, Dump);
			TestDump(*this, TEXT("The vertex stage doesn't run the inner branch"), CountOccurrences(VertexDump, TEXT("= Branch (")) == 1, Dump);
		}
	}

	return true;
}

// Tuples holding tuples and aggregates, and loops over tuples: only the elements read are built.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleNestingTest, "System.Engine.MIR.Tuple.Nesting", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleNestingTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	// A branched tuple holding a tuple and an aggregate: both arms build both elements of the inner tuple, and only the
	// attribute of the aggregate that is read.
	{
		FTestModule Test{ TestShaderPlatform };
		const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef U = Em.Subscript(Values.UV, 0);
			const FValueRef TrueStructElements[] = { Values.B, U };
			const FValueRef FalseStructElements[] = { Values.D, Em.Subscript(Values.UV, 1) };
			const FValueRef True = Em.Tuple(Em.Tuple(Values.A, U), Em.Aggregate(GetTestAggregate(), {}, TrueStructElements));
			const FValueRef False = Em.Tuple(Em.Tuple(Values.C, Em.Cos(U)), Em.Aggregate(GetTestAggregate(), {}, FalseStructElements));
			const FValueRef Tuple = Em.Branch(Values.Condition, True, False);
			const FValueRef Inner = Em.Subscript(Tuple, 0);
			const FValueRef Outputs[] = { Em.Subscript(Inner, 0), Em.Subscript(Inner, 1), Em.Subscript(Em.Subscript(Tuple, 1), 0) };
			Em.Outputs(TEXTVIEW("TupleNesting"), Outputs);
		});

		if (bBuilt)
		{
			const FString Dump = Test.Dump();
			TestDump(*this, TEXT("Both arms build the inner tuple and the aggregate"), CountMatches(Dump, TEXT("Composite \\(0: tuple<float2, float> %\\d+, 1: TupleTestStruct %\\d+\\)")) == 2, Dump);
			TestDump(*this, TEXT("Both arms build both elements of the inner tuple"), CountMatches(Dump, TEXT("Composite \\(0: float2 %\\d+, 1: float %\\d+\\)")) == 2, Dump);
			TestDump(*this, TEXT("Both arms build only the attribute of the aggregate that is read"), CountMatches(Dump, TEXT("Composite \\(0: float3 %\\d+\\) <")) == 2, Dump);
		}
	}

	// A loop over a tuple holding a tuple and an aggregate, with an exit condition. The weight only feeds the iterations,
	// yet its element stays live in the loop, while the second counter only feeds itself and is dead.
	{
		FTestModule Test{ TestShaderPlatform };
		const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef InitStructElements[] = { Values.D, Em.ConstantFloat(1.0f) };
			const FValueRef Init = Em.Tuple(Em.ConstantZero(Float(2)), Em.ConstantFloat(1.0f), Em.Tuple(Em.ConstantFloat(0.0f), Em.ConstantFloat(0.0f)), Em.Aggregate(GetTestAggregate(), {}, InitStructElements));
			const FValueRef Iteration = Em.LoopIterationValue(Init->Type);

			const FValueRef Sum = Em.Subscript(Iteration, 0);
			const FValueRef Weight = Em.Subscript(Iteration, 1);
			const FValueRef Counters = Em.Subscript(Iteration, 2);
			const FValueRef Struct = Em.Subscript(Iteration, 3);
			const FValueRef NextStructElements[] = { Em.Add(Em.Subscript(Struct, 0), Values.B), Weight };
			const FValueRef Next = Em.Tuple(
				Em.Add(Sum, Em.Multiply(Values.A, Weight)),
				Em.Multiply(Weight, Em.ConstantFloat(0.5f)),
				Em.Tuple(Em.Add(Em.Subscript(Counters, 0), Em.ConstantFloat(1.0f)), Em.Add(Em.Subscript(Counters, 1), Weight)),
				Em.Aggregate(GetTestAggregate(), {}, NextStructElements));
			const FValueRef Condition = Em.GreaterThan(Em.Subscript(Sum, 0), Em.ConstantFloat(0.25f));

			const FValueRef Loop = Em.Loop(Iteration, Init, Em.ConstantInt(4), Next, Condition);
			const FValueRef Outputs[] = { Em.Subscript(Loop, 0), Em.Subscript(Em.Subscript(Loop, 2), 0), Em.Subscript(Em.Subscript(Loop, 3), 0) };
			Em.Outputs(TEXTVIEW("TupleLoop"), Outputs);
		});

		if (bBuilt)
		{
			const FString Dump = Test.Dump();
			TestDump(*this, TEXT("The initial value keeps the sum, the weight, the read counter and the aggregate"), CountMatches(Dump, TEXT("Composite \\(0: float2 %\\d+, 1: float 1\\.00000f, 2: tuple<float, float> %\\d+, 3: TupleTestStruct %\\d+\\)")) == 1, Dump);
			TestDump(*this, TEXT("The next value keeps the same elements"), CountMatches(Dump, TEXT("Composite \\(0: float2 %\\d+, 1: float %\\d+, 2: tuple<float, float> %\\d+, 3: TupleTestStruct %\\d+\\)")) == 1, Dump);
			TestDump(*this, TEXT("Neither keeps the second counter"), CountMatches(Dump, TEXT("Composite \\(0: float [^,)]+\\) <")) == 2, Dump);
			TestDump(*this, TEXT("The weight is computed by the iterations"), CountMatches(Dump, TEXT("Operator \\(float %\\d+, float 0\\.50000f\\) \"Multiply\"")) == 1, Dump);
			TestDump(*this, TEXT("The loop exits on its condition"), CountMatches(Dump, TEXT("\\} %\\d+, tuple<[^\\n]*> %\\d+, bool %\\d+\\) <")) == 1, Dump);
		}
	}

	return true;
}

// Two nested loops accumulating into tuples. The tuple the outer loop carries holds the tuple the inner loop carries: the
// inner loop starts from it and hands its result back to the next outer iteration.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleNestedLoopsTest, "System.Engine.MIR.Tuple.NestedLoops", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleNestedLoopsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	// Half demotion, so that the values the loops carry staying full is not vacuous.
	IConsoleVariable* BackwardProp = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Material.Translator.PrecisionBackwardProp"));
	if (!TestNotNull(TEXT("Backward precision propagation CVar"), BackwardProp))
	{
		return false;
	}
	const int32 PreviousBackwardProp = BackwardProp->GetInt();
	const bool bWasSetByConsole = (BackwardProp->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	BackwardProp->Set(2, ECVF_SetByConsole);
	ON_SCOPE_EXIT
	{
		if (bWasSetByConsole)
		{
			BackwardProp->Set(PreviousBackwardProp, ECVF_SetByConsole);
		}
		else
		{
			BackwardProp->Unset(ECVF_SetByConsole);
		}
	};

	// Leaf components of the tuple the outer loop carries, tuple<float2, float, tuple<float3, float, float>, float>, the
	// inner tuple being the one the inner loop carries.
	constexpr int32 Sum = 0;
	constexpr int32 Weight = 1;
	constexpr int32 Color = 2;
	constexpr int32 Count = 3;

	const MIR::FValue* OuterLoop = nullptr;
	const MIR::FValue* InnerLoop = nullptr;
	const MIR::FValue* ColorStep = nullptr;
	const MIR::FValue* ColorRead = nullptr;

	FTestModule Test{ TestShaderPlatform };
	const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [&OuterLoop, &InnerLoop, &ColorStep, &ColorRead](FTestEmitter& Em)
	{
		const FDynamicValues Values{ Em, Em.TestInput() };
		const FValueRef Init = Em.Tuple(
			Em.ConstantZero(Float(2)),
			Em.ConstantFloat(1.0f),
			Em.Tuple(Em.ConstantZero(Float(3)), Em.ConstantFloat(0.0f), Em.ConstantFloat(0.0f)),
			Em.ConstantFloat(0.0f));
		const FValueRef Outer = Em.LoopIterationValue(Init->Type);
		const FValueRef OuterWeight = Em.Subscript(Outer, 1);

		// The inner loop accumulates a color, and a count weighted by the outer loop. Its last element only feeds itself.
		// The step added to the color is computed outside of both loops.
		const FValueRef InnerInit = Em.Subscript(Outer, 2);
		const FValueRef Inner = Em.LoopIterationValue(InnerInit->Type);
		const FValueRef InnerCount = Em.Subscript(Inner, 1);
		const FValueRef Step = Em.Multiply(Values.B, Values.D);
		const FValueRef InnerNext = Em.Tuple(
			Em.Add(Em.Subscript(Inner, 0), Step),
			Em.Add(InnerCount, OuterWeight),
			Em.Add(Em.Subscript(Inner, 2), InnerCount));
		const FValueRef InnerResult = Em.Loop(Inner, InnerInit, Em.ConstantInt(3), InnerNext, Em.LessThan(InnerCount, Em.ConstantFloat(8.0f)));

		// The outer loop adds up the count the inner loop reached, weighted, and halves the weight. Its last element only
		// feeds itself.
		const FValueRef OuterNext = Em.Tuple(
			Em.Add(Em.Subscript(Outer, 0), Em.Multiply(Values.A, Em.Subscript(InnerResult, 1))),
			Em.Multiply(OuterWeight, Em.ConstantFloat(0.5f)),
			InnerResult,
			Em.Add(Em.Subscript(Outer, 3), Em.ConstantFloat(1.0f)));
		const FValueRef OuterResult = Em.Loop(Outer, Init, Em.ConstantInt(4), OuterNext);

		OuterLoop = OuterResult;
		InnerLoop = InnerResult;
		ColorStep = Step;
		const FValueRef OuterColor = Em.Subscript(Em.Subscript(OuterResult, 2), 0);
		ColorRead = OuterColor;

		// The last output votes Half on the step the inner loop adds to its color.
		const FValueRef Outputs[] = {
			Em.Subscript(OuterResult, 0),
			Em.PrecisionCast(Em.Add(OuterColor, Values.D), MIR::EPrecisionFlags::HalfRequested),
			Em.PrecisionCast(Em.Add(Step, Values.D), MIR::EPrecisionFlags::HalfRequested),
		};
		Em.Outputs(TEXTVIEW("TupleNestedLoops"), Outputs);
	});

	if (!bBuilt || !TestTrue(TEXT("Both loops are kept"), OuterLoop && OuterLoop->IsA(MIR::VK_Loop) && InnerLoop && InnerLoop->IsA(MIR::VK_Loop)))
	{
		return true;
	}

	// Live analysis: the weight and the count are only read by the iterations, the last element of each tuple by nothing.
	const int32 OuterLiveLeafComponents[] = { Sum, Weight, Color, Count };
	TestTrue(TEXT("The outer loop keeps the sum, the weight, and the color and count of the inner tuple"), AreExactlyLeafComponentsLive(Test.Module, OuterLoop, OuterLiveLeafComponents));
	const int32 InnerLiveLeafComponents[] = { 0, 1 };
	TestTrue(TEXT("The inner loop keeps the color and the count"), AreExactlyLeafComponentsLive(Test.Module, InnerLoop, InnerLiveLeafComponents));

	// Precision: what the loops carry stays full, through both of them.
	TestTrue(TEXT("The color read out of both loops is unbounded"), EnumHasAnyFlags(ColorRead->PrecisionFlags, MIR::EPrecisionFlags::Unbounded) && !ColorRead->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestFalse(TEXT("The step the inner loop adds to its color stays full"), ColorStep->HasFlags(MIR::EValueFlags::Analysis_Half));

	return true;
}

// A uniform tuple element read by a later entry point than the one first analyzing the tuple must reach the GPU with its value.
// Stages are analyzed in reverse execution order, so the element is dead in the pixel entry point, analyzed first, and live in the vertex one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTuplePreshaderTest, "System.Engine.MIR.Tuple.Preshader", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTuplePreshaderTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	const float Defaults[] = { 1.0f, 2.0f, 3.0f, 5.0f, 7.0f, 11.0f };
	const MIR::FValue* UniformElement = nullptr;
	TArray<const MIR::FValue*> UniformParameters;

	FTestModule Test{ TestShaderPlatform };
	const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [&](FTestEmitter& Em)
	{
		const FDynamicValues Values{ Em, Em.TestInput() };
		FValueRef Scalars[6];
		for (int32 Index = 0; Index < 6; ++Index)
		{
			Scalars[Index] = Em.NamedPrimitiveUniform(FName(*FString::Printf(TEXT("TupleParameter%d"), Index)), Em.ConstantFloat(Defaults[Index]));
			UniformParameters.Add(Scalars[Index]);
		}
		const FValueRef TrueElement = Em.Vector3(Scalars[0], Scalars[1], Scalars[2]);
		const FValueRef FalseElement = Em.Vector3(Scalars[3], Scalars[4], Scalars[5]);
		UniformElement = TrueElement;

		const FValueRef Tuple = Em.Branch(Values.Condition, Em.Tuple(TrueElement, Values.A), Em.Tuple(FalseElement, Values.C));
		const FValueRef PixelOutputs[] = { Em.Subscript(Tuple, 1) };
		Em.Outputs(TEXTVIEW("TuplePixel"), PixelOutputs);
		const FValueRef VertexOutputs[] = { Em.Subscript(Tuple, 0) };
		Em.Outputs(TEXTVIEW("TupleVertex"), VertexOutputs, MIR::Stage_Vertex);
	});

	if (!bBuilt)
	{
		return false;
	}

	if (!TestTrue(TEXT("Uniform element reaches the GPU"), UniformElement->HasFlags(MIR::EValueFlags::PreshaderOut) && UniformElement->Analysis_PreshaderOffset != 0))
	{
		return false;
	}

	// Evaluate the preshader with the uniform values and read back the element.
	const UE::Shader::FPreshaderData& PreshaderData = Test.AnalysisResult.UniformTables[Test.UniformTable.Index].Preshader;
	TArray<float> Buffer;
	Buffer.Init(-1.0f, (Test.Module.GetUniformTable(Test.UniformTable).NumFloat4s + PreshaderData.Preshader2TemporarySize) * 4);
	for (int32 Index = 0; Index < UniformParameters.Num(); ++Index)
	{
		if (UniformParameters[Index]->Analysis_PreshaderOffset)
		{
			Buffer[UniformParameters[Index]->Analysis_PreshaderOffset - 1] = Defaults[Index];
		}
	}

	UE::Shader::FPreshaderDataContext DataContext(PreshaderData, Buffer);
	UE::Preshader2::Evaluate(DataContext);

	const int32 Offset = UniformElement->Analysis_PreshaderOffset - 1;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		TestEqual(FString::Printf(TEXT("Uniform element component %d"), Index), Buffer[Offset + Index], Defaults[Index]);
	}
	return true;
}

// Tuple elements are kept at full precision, as the generated code stores them in full precision locals, so half demotion
// by their consumers must not reach reads out of them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTuplePrecisionTest, "System.Engine.MIR.Tuple.Precision", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTuplePrecisionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	// Full promotion and half demotion.
	IConsoleVariable* BackwardProp = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Material.Translator.PrecisionBackwardProp"));
	if (!TestNotNull(TEXT("Backward precision propagation CVar"), BackwardProp))
	{
		return false;
	}
	// Override at console priority so a console setting doesn't win. Afterwards, restore a console setting, or drop the
	// override from the priority history otherwise.
	const int32 PreviousBackwardProp = BackwardProp->GetInt();
	const bool bWasSetByConsole = (BackwardProp->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	BackwardProp->Set(2, ECVF_SetByConsole);
	ON_SCOPE_EXIT
	{
		if (bWasSetByConsole)
		{
			BackwardProp->Set(PreviousBackwardProp, ECVF_SetByConsole);
		}
		else
		{
			BackwardProp->Unset(ECVF_SetByConsole);
		}
	};

	const MIR::FValue* ElementRead = nullptr;
	const MIR::FValue* HalfConsumer = nullptr;
	const MIR::FValue* ElementProducer = nullptr;
	const MIR::FValue* UnboundedRead = nullptr;
	const MIR::FValue* FullProducer = nullptr;
	const MIR::FValue* LaterUnboundedRead = nullptr;
	const MIR::FValue* LoopCarriedRead = nullptr;
	const MIR::FValue* LoopCarriedProducer = nullptr;
	const MIR::FValue* SiblingProducer = nullptr;
	const MIR::FValue* BoundedArmProducer = nullptr;
	const MIR::FValue* MarkedRead = nullptr;
	const MIR::FValue* MarkedProducer = nullptr;
	FTestModule Test{ TestShaderPlatform };
	const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [&](FTestEmitter& Em)
	{
		const FDynamicValues Values{ Em, Em.TestInput() };
		const FValueRef Producer = Em.Multiply(Values.B, Values.D);
		const FValueRef Tuple = Em.Branch(Values.Condition, Em.Tuple(Producer, Values.A), Em.Tuple(Em.Add(Values.B, Values.D), Values.C));
		const FValueRef Read = Em.Subscript(Tuple, 0);
		const FValueRef Sum = Em.Add(Read, Values.B);
		ElementRead = Read;
		HalfConsumer = Sum;
		ElementProducer = Producer;

		// An unbounded element (e.g. derived from time) stays unbounded when read out, so it is never narrowed.
		const FValueRef Unbounded = Em.Multiply(Values.C, Em.ConstantFloat(1000.0f));
		Unbounded->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;
		const FValueRef UnboundedTuple = Em.Branch(Values.Condition, Em.Tuple(Unbounded, Values.B), Em.Tuple(Values.A, Values.D));
		UnboundedRead = Em.Subscript(UnboundedTuple, 0);
		const FValueRef UnboundedOutputs[] = { Em.PrecisionCast(Em.Add(Em.Subscript(UnboundedTuple, 0), Values.C), MIR::EPrecisionFlags::HalfRequested) };
		Em.Outputs(TEXTVIEW("TupleUnbounded"), UnboundedOutputs);

		// A read output as is votes Full, which its tuple relays to the values the element comes from.
		const FValueRef Full = Em.Subtract(Values.B, Values.D);
		const FValueRef FullTuple = Em.Branch(Values.Condition, Em.Tuple(Full, Values.C), Em.Tuple(Em.Cos(Values.B), Values.A));
		FullProducer = Full;
		const FValueRef FullOutputs[] = { Em.Subscript(FullTuple, 0) };
		Em.Outputs(TEXTVIEW("TupleFullOutput"), FullOutputs);

		// An element becoming live after the tuple was first analyzed, whose unboundedness is only known once analyzed.
		const FValueRef UnboundedLeafComponent = Em.Multiply(Values.A, Em.ConstantFloat(2000.0f));
		UnboundedLeafComponent->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;
		const FValueRef LaterTuple = Em.Branch(Values.Condition, Em.Tuple(Values.D, Em.Multiply(UnboundedLeafComponent, Values.C)), Em.Tuple(Values.B, Values.A));
		LaterUnboundedRead = Em.Subscript(LaterTuple, 1);
		const FValueRef FirstOutputs[] = { Em.Subscript(LaterTuple, 0) };
		Em.Outputs(TEXTVIEW("TupleLaterA"), FirstOutputs);
		const FValueRef LaterOutputs[] = { Em.PrecisionCast(Em.Add(Em.Subscript(LaterTuple, 1), Values.C), MIR::EPrecisionFlags::HalfRequested) };
		Em.Outputs(TEXTVIEW("TupleLaterB"), LaterOutputs);

		// A vote only reaches the values the read element comes from, not its siblings (here read by a call, which doesn't vote).
		const FValueRef Sibling = Em.Multiply(Values.D, Values.B);
		const FValueRef SiblingTuple = Em.Branch(Values.Condition, Em.Tuple(Em.Subtract(Values.A, Values.C), Sibling), Em.Tuple(Em.Cos(Values.A), Em.Sin(Values.D)));
		SiblingProducer = Sibling;
		MIR::FFunctionHLSLDesc Desc;
		Desc.Name = TEXTVIEW("TupleSiblingFunction");
		Desc.ReturnType = Float(3);
		Desc.PushInputOnlyParameter(FName("X"), Float(3));
		Desc.Code = TEXTVIEW("return X;");
		const FValueRef CallArguments[] = { Em.Subscript(SiblingTuple, 1) };
		const FValueRef SiblingOutputs[] = { Em.PrecisionCast(Em.Add(Em.Subscript(SiblingTuple, 0), Values.C), MIR::EPrecisionFlags::HalfRequested), Em.Call(Em.FunctionHLSL(Desc), CallArguments) };
		Em.Outputs(TEXTVIEW("TupleSibling"), SiblingOutputs);

		// An element a loop carries over from an unbounded one is never narrowed: element 0 only becomes unbounded after
		// an iteration copies element 1 into it.
		const FValueRef CarriedUnbounded = Em.Multiply(Values.A, Em.ConstantFloat(4000.0f));
		CarriedUnbounded->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;
		const FValueRef LoopInit = Em.Tuple(Values.C, CarriedUnbounded);
		const FValueRef LoopIteration = Em.LoopIterationValue(LoopInit->Type);
		// What a loop carries is computed at full precision, like the value of a primitive loop: the loop votes Full on the
		// producer of its next element, which wins over the Half vote of the other output reading it.
		const FValueRef CarriedProducer = Em.Multiply(Values.A, Values.C);
		LoopCarriedProducer = CarriedProducer;
		const FValueRef LoopNext = Em.Tuple(Em.Subscript(LoopIteration, 1), CarriedProducer);
		const FValueRef CarryingLoop = Em.Loop(LoopIteration, LoopInit, Em.ConstantInt(3), LoopNext);
		LoopCarriedRead = Em.Subscript(CarryingLoop, 0);
		const FValueRef LoopCarriedOutputs[] = {
			Em.PrecisionCast(Em.Add(Em.Subscript(CarryingLoop, 0), Values.C), MIR::EPrecisionFlags::HalfRequested),
			Em.PrecisionCast(Em.Add(CarriedProducer, Values.A), MIR::EPrecisionFlags::HalfRequested),
		};
		Em.Outputs(TEXTVIEW("TupleLoopCarried"), LoopCarriedOutputs);

		// An unbounded read relays Full, also to its bounded arm.
		const FValueRef UnboundedArm = Em.Multiply(Values.C, Em.ConstantFloat(3000.0f));
		UnboundedArm->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;
		const FValueRef BoundedArm = Em.Add(Values.A, Values.C);
		BoundedArmProducer = BoundedArm;
		const FValueRef MixedTuple = Em.Branch(Values.Condition, Em.Tuple(UnboundedArm, Values.B), Em.Tuple(BoundedArm, Values.D));
		const FValueRef MixedOutputs[] = { Em.PrecisionCast(Em.Add(Em.Subscript(MixedTuple, 0), Values.A), MIR::EPrecisionFlags::HalfRequested) };
		Em.Outputs(TEXTVIEW("TupleMixedUnbounded"), MixedOutputs);
		const FValueRef Outputs[] = { Em.PrecisionCast(Sum, MIR::EPrecisionFlags::HalfRequested) };
		Em.Outputs(TEXTVIEW("TuplePrecision"), Outputs);

		// A precision cast tuple with a uniform element, used in dynamic arithmetic, still translates.
		const FValueRef Uniform = Em.NamedPrimitiveUniform(FName("TuplePrecisionUniform"), Em.ConstantFloat(3.0f));
		const FValueRef Marked = Em.PrecisionCast(Em.Tuple(Uniform, Values.A), MIR::EPrecisionFlags::HalfRequested);
		const FValueRef UniformOutputs[] = { Em.Add(Em.Subscript(Marked, 0), Em.Subscript(Values.UV, 0)), Em.Subscript(Marked, 1) };
		Em.Outputs(TEXTVIEW("TuplePrecisionUniform"), UniformOutputs);

		// A read marked Half directly, as a half material output does, stays full and relays the markup instead.
		const FValueRef MarkedElement = Em.Multiply(Values.A, Values.D);
		const FValueRef MarkedTuple = Em.Branch(Values.Condition, Em.Tuple(MarkedElement, Values.B), Em.Tuple(Em.Sin(Values.C), Values.D));
		const FValueRef MarkedElementRead = Em.Subscript(MarkedTuple, 0);
		MarkedElementRead->PrecisionFlags |= MIR::EPrecisionFlags::HalfRequested;
		MarkedRead = MarkedElementRead;
		MarkedProducer = MarkedElement;
		const FValueRef MarkedOutputs[] = { MarkedElementRead };
		Em.Outputs(TEXTVIEW("TupleMarkedRead"), MarkedOutputs);
	});

	if (!bBuilt)
	{
		return false;
	}

	TestTrue(TEXT("The consumer is demoted to half"), HalfConsumer->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestFalse(TEXT("The tuple element read stays full"), ElementRead->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestTrue(TEXT("The consumer's vote reaches the value the element comes from"), ElementProducer->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestTrue(TEXT("An unbounded element stays unbounded when read out"), EnumHasAnyFlags(UnboundedRead->PrecisionFlags, MIR::EPrecisionFlags::Unbounded));
	TestFalse(TEXT("A full read keeps the value its element comes from full"), FullProducer->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestTrue(TEXT("An element live after the tuple's first analysis stays unbounded when read out"), EnumHasAnyFlags(LaterUnboundedRead->PrecisionFlags, MIR::EPrecisionFlags::Unbounded));
	TestTrue(TEXT("An element carried by a loop is unbounded when read out"), EnumHasAnyFlags(LoopCarriedRead->PrecisionFlags, MIR::EPrecisionFlags::Unbounded) && !LoopCarriedRead->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestFalse(TEXT("The producer of an element carried by a loop stays full"), LoopCarriedProducer->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestFalse(TEXT("A vote doesn't reach the siblings of the read element"), SiblingProducer->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestFalse(TEXT("An unbounded read keeps its bounded arm full"), BoundedArmProducer->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestFalse(TEXT("A read marked Half stays full"), MarkedRead->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestTrue(TEXT("A read marked Half relays the markup to the value its element comes from"), MarkedProducer->HasFlags(MIR::EValueFlags::Analysis_Half));
	return true;
}

// Live analysis of tuples nested in tuples: reading one element of a nested tuple through a branch makes only that
// element live.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleNestedLivenessTest, "System.Engine.MIR.Tuple.NestedLiveness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleNestedLivenessTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	MIR::FValue* BranchValue = nullptr;
	MIR::FValue* TrueOuter = nullptr;
	MIR::FValue* TrueInner = nullptr;

	FTestModule Test{ TestShaderPlatform };
	const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [&BranchValue, &TrueOuter, &TrueInner](FTestEmitter& Em)
	{
		const FDynamicValues Values{ Em, Em.TestInput() };
		const FValueRef U = Em.Subscript(Values.UV, 0);

		// The leaf components are, in order: the float2 and the float of the inner tuple, then the float3.
		TrueInner = Em.Tuple(Values.A, Em.Sin(U));
		TrueOuter = Em.Tuple(FValueRef{ TrueInner }, Values.B);
		const FValueRef FalseOuter = Em.Tuple(Em.Tuple(Values.C, Em.Cos(U)), Values.D);
		BranchValue = Em.Branch(Values.Condition, TrueOuter, FalseOuter);

		const FValueRef Outputs[] = { Em.Subscript(Em.Subscript(BranchValue, 0), 1) };
		Em.Outputs(TEXTVIEW("NestedTupleLiveness"), Outputs);
	});

	if (!bBuilt || !TestTrue(TEXT("The outer tuples are branched as a whole"), BranchValue && BranchValue->IsA(MIR::VK_Branch) && TrueOuter && TrueInner) || !BranchValue || !TrueOuter || !TrueInner)
	{
		return true;
	}

	TestEqual(TEXT("Nested tuples contribute their leaf components to the outer tuple"), BranchValue->Type.GetNumLeafComponents(), 3);

	int32 NumLiveEntryPoints = 0;
	for (int32 EntryPointIndex = 0; EntryPointIndex < Test.Module.GetNumEntryPoints(); ++EntryPointIndex)
	{
		if (!IsLiveInEntryPoint(BranchValue, EntryPointIndex))
		{
			continue;
		}

		++NumLiveEntryPoints;
		const int32 LiveLeafComponents[] = { 1 };
		TestTrue(TEXT("Only the read nested element is live in the branch"), AreExactlyLeafComponentsLiveInEntryPoint(BranchValue, LiveLeafComponents, EntryPointIndex));
		TestTrue(TEXT("The arm reads its inner tuple only"), TrueOuter->IsComponentLive(0, EntryPointIndex) && !TrueOuter->IsComponentLive(1, EntryPointIndex));
		TestTrue(TEXT("The inner tuple reads its live element only"), TrueInner->IsComponentLive(1, EntryPointIndex) && !TrueInner->IsComponentLive(0, EntryPointIndex));
	}
	TestTrue(TEXT("The branch is live in some entry point"), NumLiveEntryPoints > 0);


	// An attribute of an aggregate held by a tuple: reading it leaves the other attribute and the other element dead.
	{
		MIR::FValue* AggregateBranch = nullptr;
		FTestModule AggregateTest{ TestShaderPlatform };
		const bool bAggregateBuilt = AggregateTest.BuildOrError(*this, /*bCompatibilityMode*/ false, [&AggregateBranch](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef TrueStruct[] = { Values.B, Em.Subscript(Values.UV, 0) };
			const FValueRef FalseStruct[] = { Values.D, Em.Subscript(Values.UV, 1) };

			// The leaf components are, in order: the color and the weight of the aggregate, then the float2.
			AggregateBranch = Em.Branch(Values.Condition, Em.Tuple(Em.Aggregate(GetTestAggregate(), {}, TrueStruct), Values.A), Em.Tuple(Em.Aggregate(GetTestAggregate(), {}, FalseStruct), Values.C));
			const FValueRef Outputs[] = { Em.Subscript(Em.Subscript(AggregateBranch, 0), 1) };
			Em.Outputs(TEXTVIEW("TupleAggregateLiveness"), Outputs);
		});

		if (bAggregateBuilt && TestTrue(TEXT("The tuples holding aggregates are branched as a whole"), AggregateBranch && AggregateBranch->IsA(MIR::VK_Branch)) && AggregateBranch)
		{
			TestEqual(TEXT("Aggregates contribute their leaf components to the tuple holding them"), AggregateBranch->Type.GetNumLeafComponents(), 3);

			bool bIsLive = false;
			for (int32 EntryPointIndex = 0; EntryPointIndex < AggregateTest.Module.GetNumEntryPoints(); ++EntryPointIndex)
			{
				if (!IsLiveInEntryPoint(AggregateBranch, EntryPointIndex))
				{
					continue;
				}
				bIsLive = true;
				const int32 LiveLeafComponents[] = { 1 };
				TestTrue(TEXT("Only the read attribute is live in the branch"), AreExactlyLeafComponentsLiveInEntryPoint(AggregateBranch, LiveLeafComponents, EntryPointIndex));
			}
			TestTrue(TEXT("The branch of tuples holding aggregates is live in some entry point"), bIsLive);
		}
	}
	return true;
}

// Live analysis of aggregates nested in aggregates: reading one attribute of a nested aggregate through a branch makes
// only that attribute live, including after the many leaf components of the aggregate laid out before it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRAggregateNestedLivenessTest, "System.Engine.MIR.Aggregate.NestedLiveness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRAggregateNestedLivenessTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	// The outer aggregate holds a wide aggregate followed by the inner one, whose leaf components come after its own.
	static const int32 NumWideAttributes = 50;

	static MIR::FAggregateAttribute InnerAttributes[] = {
		{ .Name = TEXT("NestedLive"), .Type = FType::MakeFloatScalar() },
		{ .Name = TEXT("NestedDead"), .Type = Float(3) },
	};
	static const MIR::FAggregate Inner = MIR::FAggregate::Declare(TEXT("NestedLivenessInner"), InnerAttributes);

	static TArray<MIR::FAggregateAttribute> WideAttributes = []()
	{
		TArray<MIR::FAggregateAttribute> Attributes;
		for (int32 Index = 0; Index < NumWideAttributes; ++Index)
		{
			Attributes.Add({ .Name = FName(TEXT("WideAttribute"), Index + 1), .Type = FType::MakeFloatScalar() });
		}
		return Attributes;
	}();
	static const MIR::FAggregate Wide = MIR::FAggregate::Declare(TEXT("NestedLivenessWide"), WideAttributes);

	static MIR::FAggregateAttribute OuterAttributes[] = {
		{ .Name = TEXT("WideNested"), .Type = FType::MakeAggregate(&Wide) },
		{ .Name = TEXT("InnerNested"), .Type = FType::MakeAggregate(&Inner) },
	};
	static const MIR::FAggregate Outer = MIR::FAggregate::Declare(TEXT("NestedLivenessOuter"), OuterAttributes);

	const int32 LiveLeafComponent = OuterAttributes[1].FirstLeafComponent + InnerAttributes[0].FirstLeafComponent;
	TestEqual(TEXT("Nested aggregates contribute their leaf components to the outer aggregate"), Outer.NumLeafComponents, NumWideAttributes + 2);
	TestEqual(TEXT("Leaf components are laid out in attribute order"), LiveLeafComponent, NumWideAttributes);

	MIR::FValue* BranchValue = nullptr;
	MIR::FValue* TrueOuter = nullptr;
	MIR::FValue* TrueInner = nullptr;

	FTestModule Test{ TestShaderPlatform };
	const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [&BranchValue, &TrueOuter, &TrueInner](FTestEmitter& Em)
	{
		const FDynamicValues Values{ Em, Em.TestInput() };
		const FValueRef U = Em.Subscript(Values.UV, 0);
		const FValueRef V = Em.Subscript(Values.UV, 1);

		auto MakeOuter = [&Em](FValueRef Seed, FValueRef NestedLive, FValueRef NestedDead) -> FValueRef
		{
			TArray<FValueRef> WideValues;
			for (int32 Index = 0; Index < NumWideAttributes; ++Index)
			{
				WideValues.Add(Em.Multiply(Seed, Em.ConstantFloat(float(Index + 2))));
			}
			const FValueRef InnerValues[] = { NestedLive, NestedDead };
			const FValueRef OuterValues[] = { Em.Aggregate(&Wide, {}, WideValues), Em.Aggregate(&Inner, {}, InnerValues) };
			return Em.Aggregate(&Outer, {}, OuterValues);
		};

		TrueOuter = MakeOuter(U, Em.Sin(U), Values.B);
		const FValueRef FalseOuter = MakeOuter(V, Em.Cos(U), Values.D);
		BranchValue = Em.Branch(Values.Condition, TrueOuter, FalseOuter);
		TrueInner = Em.Subscript(TrueOuter, 1);

		const FValueRef Outputs[] = { Em.Subscript(Em.Subscript(BranchValue, 1), 0) };
		Em.Outputs(TEXTVIEW("NestedLiveness"), Outputs);
	});

	if (!bBuilt || !TestTrue(TEXT("The outer aggregates are branched as a whole"), BranchValue && BranchValue->IsA(MIR::VK_Branch) && TrueOuter && TrueInner) || !BranchValue || !TrueOuter || !TrueInner)
	{
		return true;
	}

	int32 NumLiveEntryPoints = 0;
	for (int32 EntryPointIndex = 0; EntryPointIndex < Test.Module.GetNumEntryPoints(); ++EntryPointIndex)
	{
		if (!IsLiveInEntryPoint(BranchValue, EntryPointIndex))
		{
			continue;
		}

		++NumLiveEntryPoints;
		TestTrue(TEXT("The read nested attribute is the only live leaf component in the branch"), AreExactlyLeafComponentsLiveInEntryPoint(BranchValue, MakeArrayView(&LiveLeafComponent, 1), EntryPointIndex));
		TestTrue(TEXT("The arm reads its inner aggregate only"), TrueOuter->IsComponentLive(1, EntryPointIndex) && !TrueOuter->IsComponentLive(0, EntryPointIndex));
		TestTrue(TEXT("The inner aggregate reads its live attribute only"), TrueInner->IsComponentLive(0, EntryPointIndex) && !TrueInner->IsComponentLive(1, EntryPointIndex));
	}
	TestTrue(TEXT("The branch is live in some entry point"), NumLiveEntryPoints > 0);


	// A loop over the wide aggregate. Only the first attribute of its result is read, but each iteration computes it from
	// the last attribute of the iteration value, which is fed back to the loop.
	{
		MIR::FValue* LoopValue = nullptr;
		FTestModule LoopTest{ TestShaderPlatform };
		const bool bLoopBuilt = LoopTest.BuildOrError(*this, /*bCompatibilityMode*/ false, [&LoopValue](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef U = Em.Subscript(Values.UV, 0);

			TArray<FValueRef> InitValues;
			for (int32 Index = 0; Index < NumWideAttributes; ++Index)
			{
				InitValues.Add(Em.Multiply(U, Em.ConstantFloat(float(Index + 2))));
			}
			const FValueRef Init = Em.Aggregate(&Wide, {}, InitValues);
			const FValueRef Iteration = Em.LoopIterationValue(Init->Type);

			// The other attributes are passed through from the iteration value.
			const FValueRef Last = Em.Subscript(Iteration, NumWideAttributes - 1);
			TArray<FValueRef> NextValues;
			NextValues.SetNum(NumWideAttributes);
			NextValues[0] = Last;
			NextValues[NumWideAttributes - 1] = Em.Add(Last, U);
			const FValueRef Next = Em.Aggregate(&Wide, Iteration, NextValues);

			LoopValue = Em.Loop(Iteration, Init, Em.ConstantInt(4), Next, Em.LessThan(Last, Em.ConstantFloat(100.0f)));
			const FValueRef Outputs[] = { Em.Subscript(LoopValue, 0) };
			Em.Outputs(TEXTVIEW("WideLoopLiveness"), Outputs);
		});

		if (bLoopBuilt && TestTrue(TEXT("The loop over the wide aggregate is kept"), LoopValue && LoopValue->IsA(MIR::VK_Loop)))
		{
			bool bIsLive = false;
			for (int32 EntryPointIndex = 0; EntryPointIndex < LoopTest.Module.GetNumEntryPoints(); ++EntryPointIndex)
			{
				if (!IsLiveInEntryPoint(LoopValue, EntryPointIndex))
				{
					continue;
				}
				bIsLive = true;
				const int32 LiveLeafComponents[] = { 0, NumWideAttributes - 1 };
				TestTrue(TEXT("The read attribute and the one fed back are the only live ones in the loop"), AreExactlyLeafComponentsLiveInEntryPoint(LoopValue, LiveLeafComponents, EntryPointIndex));
			}
			TestTrue(TEXT("The loop is live in some entry point"), bIsLive);
		}
	}
	return true;
}

// Live analysis through a tree of tuples and aggregates nested six levels deep: each leaf component read on its own
// through a branch is the only live one, and a loop over the tree keeps the leaf component read and the one it is
// computed from.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRNestedTreeLivenessTest, "System.Engine.MIR.NestedTreeLiveness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRNestedTreeLivenessTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	// Makes a leaf component from a scalar seed, so the leaf components of a value all differ, as do those of values
	// made from other seeds.
	auto MakeSeededLeafComponent = [](MIR::FEmitter& Em, FValueRef Seed, int32 LeafComponent, FType Type)
	{
		return Em.Cast(Em.Multiply(Seed, Em.ConstantFloat(float(LeafComponent + 2))), Type);
	};

	for (int32 ReadLeafComponent = 0; ReadLeafComponent < NumTreeLeafComponents; ++ReadLeafComponent)
	{
		MIR::FValue* BranchValue = nullptr;
		FTestModule Test{ TestShaderPlatform };
		const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [&BranchValue, &MakeSeededLeafComponent, ReadLeafComponent](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef U = Em.Subscript(Values.UV, 0);
			const FValueRef V = Em.Subscript(Values.UV, 1);
			const FType TreeType = MakeTreeType(Em);
			const FValueRef True = BuildTreeValue(Em, TreeType, 0, [&Em, &MakeSeededLeafComponent, U](int32 LeafComponent, FType Type) { return MakeSeededLeafComponent(Em, U, LeafComponent, Type); });
			const FValueRef False = BuildTreeValue(Em, TreeType, 0, [&Em, &MakeSeededLeafComponent, V](int32 LeafComponent, FType Type) { return MakeSeededLeafComponent(Em, V, LeafComponent, Type); });
			BranchValue = Em.Branch(Values.Condition, True, False);

			const FValueRef Outputs[] = { ReadTreeLeafComponent(Em, BranchValue, ReadLeafComponent) };
			Em.Outputs(TEXTVIEW("TreeLiveness"), Outputs);
		});

		if (!bBuilt || !TestTrue(FString::Printf(TEXT("Leaf component %d: the trees are branched as a whole"), ReadLeafComponent), BranchValue && BranchValue->IsA(MIR::VK_Branch)) || !BranchValue)
		{
			continue;
		}

		TestEqual(FString::Printf(TEXT("Leaf component %d: number of leaf components of the tree"), ReadLeafComponent), BranchValue->Type.GetNumLeafComponents(), NumTreeLeafComponents);
		const int32 ExpectedLeafComponents[] = { ReadLeafComponent };
		TestTrue(FString::Printf(TEXT("Leaf component %d: only the leaf component read is live in the branch"), ReadLeafComponent), AreExactlyLeafComponentsLive(Test.Module, BranchValue, ExpectedLeafComponents));

	}

	// A loop over the tree. Each iteration computes the first DeepX from the last one, which accumulates; the other
	// leaf components are passed through. Reading the first DeepX of the result keeps those two leaf components only.
	{
		MIR::FValue* LoopValue = nullptr;
		FTestModule Test{ TestShaderPlatform };
		const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [&LoopValue, &MakeSeededLeafComponent](FTestEmitter& Em)
		{
			const FDynamicValues Values{ Em, Em.TestInput() };
			const FValueRef U = Em.Subscript(Values.UV, 0);
			const FType TreeType = MakeTreeType(Em);
			const FValueRef Init = BuildTreeValue(Em, TreeType, 0, [&Em, &MakeSeededLeafComponent, U](int32 LeafComponent, FType Type) { return MakeSeededLeafComponent(Em, U, LeafComponent, Type); });
			const FValueRef Iteration = Em.LoopIterationValue(TreeType);
			const FValueRef Last = ReadTreeLeafComponent(Em, Iteration, TreeLeafComponentLastDeepX);
			const FValueRef Next = BuildTreeValue(Em, TreeType, 0, [&Em, Iteration, Last, U](int32 LeafComponent, FType Type)
			{
				if (LeafComponent == TreeLeafComponentFirstDeepX)
				{
					return Last;
				}
				if (LeafComponent == TreeLeafComponentLastDeepX)
				{
					return Em.Add(Last, U);
				}
				return ReadTreeLeafComponent(Em, Iteration, LeafComponent);
			});

			LoopValue = Em.Loop(Iteration, Init, Em.ConstantInt(4), Next, Em.LessThan(Last, Em.ConstantFloat(100.0f)));
			const FValueRef Outputs[] = { ReadTreeLeafComponent(Em, LoopValue, TreeLeafComponentFirstDeepX) };
			Em.Outputs(TEXTVIEW("TreeLoopLiveness"), Outputs);
		});

		if (bBuilt && TestTrue(TEXT("The loop over the tree is kept"), LoopValue && LoopValue->IsA(MIR::VK_Loop)))
		{
			const int32 ExpectedLeafComponents[] = { TreeLeafComponentFirstDeepX, TreeLeafComponentLastDeepX };
			TestTrue(TEXT("The leaf component read and the one fed back are the only live ones in the loop"), AreExactlyLeafComponentsLive(Test.Module, LoopValue, ExpectedLeafComponents));
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
