// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -g -O0 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -g -O0 -c -o %t.o %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -g -O2 -c -o %t.optimized.o %s

// Closed variants keep their own scopes for local types and the wrappers that
// refer to them. Local types, static locals, imported entities and labels retain
// consistent debug information when emitting Linux AArch64 objects.

extern void inspect(const void*);
extern void consume(int);

template<typename T> struct Box { T Value; };
namespace Imported { struct Item { int Value; }; }

__attribute__((always_inline)) inline void inlined(int Value)
{
	struct InlineLocal { int Value; };
	InlineLocal Local{Value};
	inspect(&Local);
}

// CHECK-LABEL: define dso_local void @types(
// CHECK-SAME: !dbg ![[OPEN:[0-9]+]]
// CHECK-LABEL: define dso_local void @__RTFM.types(
// CHECK-SAME: !dbg ![[CLOSED:[0-9]+]]
// CHECK-DAG: ![[CLOSED]] = distinct !DISubprogram(name: "types", linkageName: "__RTFM.types", {{.*}}retainedNodes: ![[RETAINED:[0-9]+]]
// CHECK-DAG: ![[LOCAL:[0-9]+]] = distinct !DICompositeType(tag: DW_TAG_structure_type, name: "Local", scope: ![[CLOSED]],
// CHECK-DAG: ![[NESTED:[0-9]+]] = distinct !DICompositeType(tag: DW_TAG_structure_type, name: "Nested", scope: ![[LOCAL]],
// CHECK-DAG: ![[ALIAS:[0-9]+]] = !DIDerivedType(tag: DW_TAG_typedef, name: "Alias", scope: ![[CLOSED]], {{.*}}baseType: ![[LOCAL]]
// CHECK-DAG: ![[CONST:[0-9]+]] = !DIDerivedType(tag: DW_TAG_const_type, baseType: ![[ALIAS]]
// CHECK-DAG: ![[POINTER:[0-9]+]] = !DIDerivedType(tag: DW_TAG_pointer_type, {{.*}}baseType: ![[CONST]]
// CHECK-DAG: ![[ARRAY:[0-9]+]] = !DICompositeType(tag: DW_TAG_array_type, baseType: ![[LOCAL]],
// CHECK-DAG: ![[BLOCK:[0-9]+]] = distinct !DILexicalBlock(scope: ![[CLOSED]],
// CHECK-DAG: ![[BLOCKTYPE:[0-9]+]] = distinct !DICompositeType(tag: DW_TAG_structure_type, name: "BlockLocal", scope: ![[CLOSED]],
// CHECK-DAG: ![[ENUM:[0-9]+]] = !DICompositeType(tag: DW_TAG_enumeration_type, name: "Kind", scope: ![[CLOSED]],
// CHECK-DAG: ![[LOCALVAR:[0-9]+]] = !DILocalVariable(name: "Object", scope: ![[CLOSED]], {{.*}}type: ![[LOCAL]])
// CHECK-DAG: ![[IMPORT:[0-9]+]] = !DIImportedEntity(tag: DW_TAG_imported_declaration, scope: ![[CLOSED]],
// CHECK-DAG: ![[RETAINED]] = !{{\{.*}}![[IMPORT]]{{.*}}}
// CHECK-DAG: ![[LAMBDA:[0-9]+]] = distinct !DICompositeType(tag: DW_TAG_class_type, scope: ![[CLOSED]],
// CHECK-DAG: ![[CALL:[0-9]+]] = distinct !DISubprogram(name: "operator()", linkageName: "__RTFM.{{[^"]+}}", scope: ![[LAMBDA]],
// CHECK-DAG: ![[LAMBDALOCAL:[0-9]+]] = distinct !DICompositeType(tag: DW_TAG_structure_type, name: "LambdaLocal", scope: ![[CALL]],
// CHECK-DAG: !{{[0-9]+}} = !DILabel(scope: ![[CLOSED]], name: "Finish",
// CHECK-DAG: !{{[0-9]+}} = distinct !DIGlobalVariable(name: "Counter", {{.*}}scope: ![[OPEN]],
extern "C" void types(int Value)
{
	struct Local
	{
		struct Nested { int Value; };
		int Value;
	};
	using Alias = Local;
	Local Object{Value};
	const Alias* Pointer = &Object;
	Local& Reference = Object;
	Local Array[2] = {{Value}, {Value + 1}};
	Local::Nested Nested{Value};
	Box<Local> Wrapped{{Value}};
	static int Counter;
	using Imported::Item;
	Item ImportedObject{Value};
	inspect(Pointer);
	inspect(&Reference);
	inspect(Array);
	inspect(&Nested);
	inspect(&Wrapped);
	inspect(&ImportedObject);
	inspect(&Counter);
	{
		struct BlockLocal { int Value; };
		enum Kind { First, Second };
		BlockLocal Block{1};
		Kind Selection = Value ? First : Second;
		inspect(&Block);
		inspect(&Selection);
	}
	inlined(Value);
	auto Lambda = [Value]()
	{
		struct LambdaLocal { int Value; };
		LambdaLocal Object{Value};
		inspect(&Object);
	};
	Lambda();
	if (Value) goto Finish;
	consume(Value);
Finish:
	consume(++Counter);
}
