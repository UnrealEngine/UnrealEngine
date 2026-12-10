// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "INiagaraCompiler.h"
#include "NiagaraCommon.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/StrongObjectPtr.h"

class ITransaction;
class UTransactor;
class UTransBuffer;

/** Isolates transient fixture transactions while preserving the editor undo buffer. */
class FNiagaraTestScopedUndoBuffer
{
public:
	FNiagaraTestScopedUndoBuffer();

private:
	TStrongObjectPtr<UTransactor> OriginalBuffer;
	TStrongObjectPtr<UTransBuffer> TestBuffer;
	TGuardValue<TObjectPtr<UTransactor>> BufferGuard;
	TGuardValue<ITransaction*> TransactionGuard;
};

class UNiagaraEmitter;
class UNiagaraGraph;
class UNiagaraScript;
class UNiagaraSystem;
struct FVersionedNiagaraEmitterData;

/** Fixture and translation helpers for tests that exercise the Niagara graph to HLSL translator and the system compile. */
namespace FNiagaraCompilationTestUtilities
{
	/**
	 * Creates a transient system holding one CPU emitter. With bAddDefaultModules the emitter and system get the same default
	 * modules (emitter and system state, spawn rate, renderer and so on) as newly created editor assets; otherwise the emitter
	 * stacks are empty. The system has no view model, so its compile mode is chosen by the compiling manager alone.
	 */
	UNiagaraSystem* CreateSystemWithCpuEmitter(bool bAddDefaultModules);

	/**
	 * Creates a transient module script that reads the static bool module input Module.<InputName> and writes it to OutputName.
	 * Called from a system stack, the input becomes the system scoped static variable Constants.<Module>.<InputName>.
	 */
	UNiagaraScript* CreateStaticPassThroughModule(FName InputName, FName OutputName);

	/** Creates a transient module script whose body is one custom hlsl node, with the module's parameter map wired through its MapIn and MapOut pins. */
	UNiagaraScript* CreateCustomHlslModule(const FString& Hlsl);

	/** The emitter data of the system's first emitter handle, or null. */
	FVersionedNiagaraEmitterData* GetFirstEmitterData(UNiagaraSystem& System);

	/** The graph that holds the stacks of the system's first emitter, or null. */
	UNiagaraGraph* GetFirstEmitterGraph(UNiagaraSystem& System);

	/**
	 * Translates one script of a system to HLSL on the calling thread, through the same precompile and translator entry points
	 * the compile uses, without compiling the result. Returns false, with the reason in OutFailure, when no translation request
	 * could be built for the script. OutHlsl, when given, receives the generated HLSL.
	 */
	bool Translate(UNiagaraScript& Script, UNiagaraSystem& OwningSystem, FNiagaraTranslateResults& OutResults, FString& OutFailure, ENiagaraSimTarget SimTarget = ENiagaraSimTarget::CPUSim, FString* OutHlsl = nullptr);

	/** Compiles every script of the system and waits for the results, GPU shaders excluded. */
	bool CompileSystem(UNiagaraSystem& System);

	/** The translate events of one severity, for assertions on diagnostics and for readable failure messages. */
	TArray<FNiagaraCompileEvent> GetEvents(const FNiagaraTranslateResults& Results, ENiagaraCompileEventSeverity Severity);

	/** All translate events as one line each, for failure messages. */
	FString DescribeEvents(const FNiagaraTranslateResults& Results);
}
